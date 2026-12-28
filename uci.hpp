// uci.hpp - talk to a UCI engine (Stockfish) through pipes.
#pragma once
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <mutex>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ch {

// Score from the point of view of the side to move.
// mate: v>0 -> side to move mates in v, v<0 -> is mated in -v.
// v == -1000 with mate is a sentinel for "already checkmated".
struct Score {
	bool mate = false;
	int v = 0;
	Score neg() const { Score s; s.mate = mate; s.v = -v; return s; }
	int cp() const {
		if (!mate) return v;
		return v > 0 ? 10000 - v : -10000 - v;
	}
};

// Lichess-style win percentage (0..100) for the side the score belongs to.
inline double winPct(const Score &s) {
	if (s.mate) return s.v > 0 ? 100.0 : 0.0;
	double cp = std::max(-1000, std::min(1000, s.v));
	return 50.0 + 50.0 * (2.0 / (1.0 + std::exp(-0.00368208 * cp)) - 1.0);
}

struct Line {
	Score score;
	std::vector<std::string> pv;
	int depth = 0;
};

struct Analysis {
	std::vector<Line> lines; // index = multipv-1
	std::string best;
};

class Engine {
#ifdef _WIN32
	HANDLE proc_ = nullptr;
#else
	pid_t pid_ = -1;
#endif
	int wfd_ = -1;
	FILE *rf_ = nullptr;
	std::string name_;

  public:
	Engine() = default;
	Engine(const Engine &) = delete;
	Engine &operator=(const Engine &) = delete;
	~Engine() { stop(); }

	const std::string &name() const { return name_; }

	bool start(const std::string &path, std::string &err) {
#ifdef _WIN32
		static std::mutex m; // stop engines started side by side inheriting each other's pipes
		std::lock_guard<std::mutex> lock(m);
		SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
		HANDLE inR, inW, outR, outW;
		if (!CreatePipe(&inR, &inW, &sa, 0)) { err = "pipe failed"; return false; }
		if (!CreatePipe(&outR, &outW, &sa, 0)) { CloseHandle(inR); CloseHandle(inW); err = "pipe failed"; return false; }
		SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
		STARTUPINFOA si{};
		si.cb = sizeof si;
		si.dwFlags = STARTF_USESTDHANDLES;
		si.hStdInput = inR;
		si.hStdOutput = outW;
		PROCESS_INFORMATION pi{};
		std::string cmd = "\"" + path + "\"";
		BOOL made = CreateProcessA(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
		CloseHandle(inR);
		CloseHandle(outW);
		if (!made) { CloseHandle(inW); CloseHandle(outR); err = "could not start '" + path + "'"; return false; }
		CloseHandle(pi.hThread);
		proc_ = pi.hProcess;
		wfd_ = _open_osfhandle((intptr_t)inW, 0);
		rf_ = _fdopen(_open_osfhandle((intptr_t)outR, _O_RDONLY), "r");
#else
		signal(SIGPIPE, SIG_IGN);
		int in[2], out[2];
		// close-on-exec: several engines run side by side and must not hold each other's pipes open
		if (pipe2(in, O_CLOEXEC) || pipe2(out, O_CLOEXEC)) { err = "pipe failed"; return false; }
		pid_ = fork();
		if (pid_ < 0) { err = "fork failed"; return false; }
		if (pid_ == 0) {
			dup2(in[0], 0);
			dup2(out[1], 1);
			int nul = open("/dev/null", 1);
			if (nul >= 0) dup2(nul, 2);
			close(in[0]); close(in[1]); close(out[0]); close(out[1]);
			char *argv[] = {const_cast<char *>(path.c_str()), nullptr};
			execvp(path.c_str(), argv);
			_exit(127);
		}
		close(in[0]);
		close(out[1]);
		wfd_ = in[1];
		rf_ = fdopen(out[0], "r");
#endif
		send("uci");
		std::string l;
		bool ok = false;
		while (recv(l)) {
			if (l.rfind("id name ", 0) == 0) name_ = l.substr(8);
			if (l == "uciok") { ok = true; break; }
		}
		if (!ok) { err = "'" + path + "' did not answer the UCI handshake"; stop(); return false; }
		ready();
		return true;
	}

	void stop() {
#ifdef _WIN32
		if (proc_) {
			send("quit");
			closePipes();
			if (WaitForSingleObject(proc_, 1000) != WAIT_OBJECT_0) TerminateProcess(proc_, 0);
			CloseHandle(proc_);
			proc_ = nullptr;
		}
#else
		if (pid_ > 0) {
			send("quit");
			closePipes();
			kill(pid_, SIGTERM);
			int st;
			waitpid(pid_, &st, 0);
			pid_ = -1;
		}
#endif
	}

	void closePipes() {
		if (wfd_ >= 0) close(wfd_);
		wfd_ = -1;
		if (rf_) fclose(rf_);
		rf_ = nullptr;
	}

	void send(const std::string &s) {
		if (wfd_ < 0) return;
		std::string l = s + "\n";
		auto r = write(wfd_, l.c_str(), (unsigned)l.size());
		(void)r;
	}
	bool recv(std::string &line) {
		if (!rf_) return false;
		line.clear();
		int c;
		while ((c = fgetc(rf_)) != EOF && c != '\n')
			if (c != '\r') line += (char)c;
		return c != EOF || !line.empty();
	}
	void option(const std::string &n, const std::string &v) { send("setoption name " + n + " value " + v); }
	void ready() {
		send("isready");
		std::string l;
		while (recv(l)) if (l == "readyok") return;
		throw std::runtime_error("engine closed unexpectedly");
	}
	void newGame() { send("ucinewgame"); ready(); }

	// depth or movetime(ms); movetime wins if > 0
	Analysis analyse(const std::string &fen, int depth, int movetime, int mpv = 1) {
		option("MultiPV", std::to_string(mpv));
		send("position fen " + fen);
		send(movetime > 0 ? "go movetime " + std::to_string(movetime) : "go depth " + std::to_string(depth));
		Analysis a;
		std::string l;
		while (recv(l)) {
			if (l.rfind("bestmove", 0) == 0) {
				std::istringstream is(l);
				std::string t, m;
				is >> t >> m;
				a.best = (m == "(none)" || m == "0000") ? "" : m;
				return a;
			}
			if (l.rfind("info", 0) != 0) continue;
			std::istringstream is(l);
			std::string t;
			is >> t;
			int depth_ = 0, mp = 1;
			Score sc;
			bool hasScore = false, bound = false;
			std::vector<std::string> pv;
			while (is >> t) {
				if (t == "depth") is >> depth_;
				else if (t == "multipv") is >> mp;
				else if (t == "score") {
					std::string k;
					int v = 0;
					is >> k >> v;
					sc.mate = (k == "mate");
					sc.v = v;
					hasScore = true;
				} else if (t == "lowerbound" || t == "upperbound") bound = true;
				else if (t == "pv") {
					std::string m;
					while (is >> m) pv.push_back(m);
				} else if (t == "string") break;
			}
			if (!hasScore || pv.empty() || bound || mp < 1 || mp > 32) continue;
			if ((int)a.lines.size() < mp) a.lines.resize(mp);
			a.lines[mp - 1].score = sc;
			a.lines[mp - 1].pv = pv;
			a.lines[mp - 1].depth = depth_;
		}
		throw std::runtime_error("engine closed unexpectedly");
	}
};

} // namespace ch
