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
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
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
	int rfd_ = -1;
	std::string buf_;     // bytes read from the engine but not yet returned as lines
	bool alive_ = false;  // false once the process died or stopped answering
	std::string name_;

  public:
	Engine() = default;
	Engine(const Engine &) = delete;
	Engine &operator=(const Engine &) = delete;
	~Engine() { stop(); }

	const std::string &name() const { return name_; }
	bool alive() const { return alive_; }
	int handshakeMs = 15000; // a program that does not speak UCI must not freeze the caller

	bool start(const std::string &path, std::string &err) {
		stop();
		buf_.clear();
#ifdef _WIN32
		static std::mutex m; // stop engines started side by side inheriting each other's pipes
		std::lock_guard<std::mutex> lock(m);
		SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
		HANDLE inR, inW, outR, outW;
		if (!CreatePipe(&inR, &inW, &sa, 0)) { err = "pipe failed"; return false; }
		if (!CreatePipe(&outR, &outW, &sa, 0)) { CloseHandle(inR); CloseHandle(inW); err = "pipe failed"; return false; }
		SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
		STARTUPINFOW si{};
		si.cb = sizeof si;
		si.dwFlags = STARTF_USESTDHANDLES;
		si.hStdInput = inR;
		si.hStdOutput = outW;
		PROCESS_INFORMATION pi{};
		// paths from Qt are UTF-8, paths from argv/getenv are in the ANSI code page
		UINT cp = CP_UTF8;
		int len = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
		if (!len) { cp = CP_ACP; len = MultiByteToWideChar(cp, 0, path.c_str(), -1, nullptr, 0); }
		std::wstring wide(len > 0 ? len - 1 : 0, L'\0');
		if (len > 1) MultiByteToWideChar(cp, 0, path.c_str(), -1, &wide[0], len);
		std::wstring cmd = L"\"" + wide + L"\"";
		BOOL made = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
		CloseHandle(inR);
		CloseHandle(outW);
		if (!made) { CloseHandle(inW); CloseHandle(outR); err = "could not start '" + path + "'"; return false; }
		CloseHandle(pi.hThread);
		proc_ = pi.hProcess;
		wfd_ = _open_osfhandle((intptr_t)inW, 0);
		rfd_ = _open_osfhandle((intptr_t)outR, _O_RDONLY);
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
		rfd_ = out[0];
#endif
		alive_ = true;
		send("uci");
		std::string l;
		bool ok = false;
		auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(handshakeMs);
		while (std::chrono::steady_clock::now() < until && recv(l, handshakeMs)) {
			if (l.rfind("id name ", 0) == 0) name_ = l.substr(8);
			if (l == "uciok") { ok = true; break; }
		}
		if (ok) {
			try { ready(); } catch (const std::exception &) { ok = false; }
		}
		if (!ok) { err = "'" + path + "' did not answer the UCI handshake (is it a UCI chess engine?)"; stop(); return false; }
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
			int st;
			bool gone = false;
			for (int i = 0; i < 100 && !gone; i++) { // give it a second to leave on its own
				gone = waitpid(pid_, &st, WNOHANG) != 0;
				if (!gone) usleep(10000);
			}
			if (!gone) { kill(pid_, SIGKILL); waitpid(pid_, &st, 0); }
			pid_ = -1;
		}
#endif
		alive_ = false;
	}

	void closePipes() {
		if (wfd_ >= 0) close(wfd_);
		wfd_ = -1;
		if (rfd_ >= 0) close(rfd_);
		rfd_ = -1;
	}

	void send(const std::string &s) {
		if (wfd_ < 0) return;
		std::string l = s + "\n";
		auto r = write(wfd_, l.c_str(), (unsigned)l.size());
		(void)r;
	}
	// Next line from the engine. Returns false at end of file or after `timeoutMs` of silence.
	bool recv(std::string &line, int timeoutMs) {
		line.clear();
		if (rfd_ < 0) return false;
		for (;;) {
			size_t nl = buf_.find('\n');
			if (nl != std::string::npos) {
				line = buf_.substr(0, nl);
				buf_.erase(0, nl + 1);
				if (!line.empty() && line.back() == '\r') line.pop_back();
				return true;
			}
			if (!waitReadable(timeoutMs)) break;
			char tmp[4096];
			auto n = read(rfd_, tmp, sizeof tmp);
			if (n <= 0) break;
			buf_.append(tmp, (size_t)n);
		}
		alive_ = false;
		return false;
	}
	bool waitReadable(int timeoutMs) {
#ifdef _WIN32
		HANDLE h = (HANDLE)_get_osfhandle(rfd_);
		for (ULONGLONG until = GetTickCount64() + timeoutMs;;) {
			DWORD avail = 0;
			if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) return true; // broken pipe: let read() report it
			if (avail) return true;
			if (GetTickCount64() >= until) return false;
			Sleep(2);
		}
#else
		pollfd p{rfd_, POLLIN, 0};
		int r;
		do r = poll(&p, 1, timeoutMs);
		while (r < 0 && errno == EINTR);
		return r > 0;
#endif
	}
	void option(const std::string &n, const std::string &v) { send("setoption name " + n + " value " + v); }
	void ready() {
		send("isready");
		std::string l;
		while (recv(l, handshakeMs)) if (l == "readyok") return;
		alive_ = false;
		throw std::runtime_error("engine closed or stopped responding");
	}
	void newGame() { send("ucinewgame"); ready(); }

	// depth or movetime(ms); movetime wins if > 0
	Analysis analyse(const std::string &fen, int depth, int movetime, int mpv = 1) {
		option("MultiPV", std::to_string(mpv));
		send("position fen " + fen);
		send(movetime > 0 ? "go movetime " + std::to_string(movetime) : "go depth " + std::to_string(depth));
		Analysis a;
		std::string l;
		const int quiet = movetime > 0 ? movetime + 30000 : 600000; // longest silence we accept
		while (recv(l, quiet)) {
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
		alive_ = false;
		throw std::runtime_error("engine closed or stopped responding");
	}
};

} // namespace ch
