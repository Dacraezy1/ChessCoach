// generator.hpp - endless tactical puzzles from engine self-play.
// Games start from random openings and include deliberate inaccuracies so that tactics arise. A position
// becomes a puzzle only if a deeper search confirms one clearly winning first move.
#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

#include "puzzles.hpp"

namespace ch {

enum class Difficulty { Easy = 0, Medium = 1, Hard = 2 };
inline const char *difficultyName(Difficulty d) { return d == Difficulty::Easy ? "Easy" : d == Difficulty::Medium ? "Medium" : "Hard"; }
inline Difficulty difficultyOf(int rating) { return rating < 950 ? Difficulty::Easy : rating < 1200 ? Difficulty::Medium : Difficulty::Hard; }

class PuzzleGenerator {
	Engine &e;
	std::mt19937 rng;
	Position pos;
	std::set<std::string> seen;
	int plies = 0, prevCaptureSq = -1;

	Analysis eval(const Position &p, int depth, int mpv) { return evalPosition(e, p, depth, 0, mpv); }
	void newGame() { pos = Position(); plies = 0; prevCaptureSq = -1; }

  public:
	PuzzleGenerator(Engine &engine, unsigned seed) : e(engine), rng(seed) {}

	// Verify that `P` is a puzzle. recapSq: a "find the recapture" position is too obvious to keep.
	std::optional<Puzzle> verify(const Position &P, int recapSq = -1, int depth = 14) {
		Position pos = P;
		int mover = P.stm, base = matDiff(P, mover);
		std::vector<Move> seq;
		bool mate = false, mateLine = false;
		std::string runnerUp;
		for (int step = 0; step < 4; step++) {
			Analysis a = eval(pos, step ? depth - 1 : depth, 2);
			if (a.lines.empty() || a.lines[0].pv.empty()) return std::nullopt;
			Score b = a.lines[0].score;
			Move m;
			if (!findLegal(pos, a.lines[0].pv[0], m)) return std::nullopt;
			bool wins = b.mate ? b.v > 0 : b.v >= 230;
			bool second = a.lines.size() > 1 && !a.lines[1].pv.empty();
			Score s = second ? a.lines[1].score : Score{};
			bool unique = !second || (b.mate && b.v > 0 ? (s.mate ? s.v <= 0 || (s.v - b.v >= 3 && b.v == 1) : s.v < 400) : !s.mate && b.v - s.v >= (step ? 150 : 200) && (step || s.v < 180));
			if (step == 0) {
				if (!wins || !unique || P.legal().size() < 3) return std::nullopt;
				if (m.to == recapSq && capturedType(P, m)) return std::nullopt;
				mateLine = b.mate;
				Move sm;
				if (second && findLegal(P, a.lines[1].pv[0], sm))
					runnerUp = "Why only this move: the next best try, " + P.san(sm) + ", leaves " + evalWords(winPct(s), colorName(mover), colorName(1 - mover)) + ".";
			} else if (!wins || (!unique && !mateLine)) break; // stop where the solution is no longer forced
			seq.push_back(m);
			pos = pos.after(m);
			if (pos.legal().empty()) {
				if (!pos.inCheck()) return std::nullopt;
				mate = true;
				break;
			}
			if (!mateLine && settledDiff(pos, mover) - base >= 2 && step >= 0) {
				// material is secured: only continue if the reply still leaves a forcing follow-up
				Analysis r = eval(pos, depth - 2, 1);
				Move rm;
				if (r.lines.empty() || r.lines[0].pv.empty() || !findLegal(pos, r.lines[0].pv[0], rm)) break;
				if (!pos.inCheck() || settledDiff(pos.after(rm), mover) - base >= 2) break;
			}
			Analysis r = eval(pos, depth - 2, 1);
			Move rm;
			if (r.lines.empty() || r.lines[0].pv.empty() || !findLegal(pos, r.lines[0].pv[0], rm)) return std::nullopt;
			seq.push_back(rm);
			pos = pos.after(rm);
		}
		if (seq.size() % 2 == 0 && !seq.empty()) seq.pop_back(); // a solution ends on the solver's move
		if (seq.empty() || (mateLine && !mate)) return std::nullopt;
		Position end = P;
		for (auto &m : seq) end = end.after(m);
		if (!mate && settledDiff(end, mover) - base < 2) return std::nullopt;

		Puzzle z;
		z.generated = true;
		z.fen = P.fen();
		z.id = "x" + std::to_string(std::hash<std::string>{}(P.key()));
		z.title = colorName(mover) + " to move";
		z.note = runnerUp;
		for (auto &m : seq) z.sol.push_back(m.uci());
		Move m1 = seq[0];
		Position A = P.after(m1);
		auto d = describeMove(P, m1);
		auto says = [&](const char *k) { for (auto &s : d) if (s.find(k) != std::string::npos) return true; return false; };
		int userMoves = (int)(seq.size() + 1) / 2;
		auto &th = z.themes;
		if (mate) {
			th.push_back("mate");
			th.push_back("mateIn" + std::to_string(std::min(userMoves, 4)));
			auto mp = matePattern(end);
			if (mp.second == "backrank") th.push_back("backRank");
			else if (mp.second == "smothered") th.push_back("smothered");
			else if (mp.second == "doublecheck") th.push_back("doubleCheck");
		}
		if (says("forks")) th.push_back("fork");
		if (says("pins the")) th.push_back("pin");
		if (says("skewers")) th.push_back("skewer");
		if (says("uncovers")) th.push_back("discovered");
		if (says("free ")) th.push_back("hangingPiece");
		for (auto &m : seq) if (m.promo) { th.push_back("promotion"); break; }
		SacInfo sac = detectSacrifice(P, seq);
		if (sac.points >= 2) th.push_back("sacrifice");
		if (nonPawnMaterial(P) <= 16) th.push_back("endgame");
		if (th.empty() || (th.size() == 1 && th[0] == "endgame")) th.push_back("tactic");

		int rating = 800 + 200 * (userMoves - 1);
		if (!capturedType(P, m1) && !A.inCheck()) rating += 250;
		if (sac.points >= 2) rating += 250;
		// anything subtler than grabbing a loose piece or a mate in one needs real thought
		if (!says("free ") && !(mate && userMoves == 1) && (says("forks") || says("pins the") || says("skewers") || says("uncovers") || see(P, m1) <= 0)) rating += 150;
		Analysis shallow = eval(P, 4, 1);
		if (shallow.lines.empty() || shallow.lines[0].pv.empty() || shallow.lines[0].pv[0] != z.sol[0]) rating += 200;
		z.rating = std::min(2200, rating);
		return z;
	}

	// Advance the self-play game by one ply; returns a puzzle if the current position is one.
	std::optional<Puzzle> step() {
		if (plies >= 140 || pos.status() != Status::Ongoing) newGame();
		Analysis a = eval(pos, 8, 4);
		if (a.lines.empty() || a.lines[0].pv.empty()) { newGame(); return std::nullopt; }
		std::optional<Puzzle> found;
		if (plies >= 8 && a.lines.size() >= 2 && !a.lines[1].pv.empty()) {
			Score b = a.lines[0].score, s = a.lines[1].score;
			bool cand = b.mate ? b.v > 0 && b.v <= 4 && !(s.mate && s.v > 0 && s.v - b.v < 3) : !s.mate && b.v >= 250 && b.v - s.v >= 200 && s.v < 220;
			if (cand && std::abs(matDiff(pos, pos.stm)) <= 6 && seen.insert(pos.key()).second) found = verify(pos, prevCaptureSq);
		}
		double r = std::uniform_real_distribution<>(0, 1)(rng);
		size_t pick = 0;
		if (plies < 8) pick = std::uniform_int_distribution<size_t>(0, a.lines.size() - 1)(rng);
		else if (r < 0.25) pick = std::uniform_int_distribution<size_t>(0, a.lines.size() - 1)(rng);
		Move m;
		if (a.lines[pick].pv.empty() || !findLegal(pos, a.lines[pick].pv[0], m)) { newGame(); return found; }
		if (plies >= 8 && r > 0.93) { // an occasional human-like slip
			auto all = pos.legal();
			m = all[std::uniform_int_distribution<size_t>(0, all.size() - 1)(rng)];
		}
		prevCaptureSq = capturedType(pos, m) ? m.to : -1;
		pos = pos.after(m);
		plies++;
		// a long one-sided game produces little of value
		if (plies > 30 && std::abs(matDiff(pos, WHITE)) > 9) newGame();
		return found;
	}
};

// Background producer: keeps a few puzzles of the wanted difficulty/theme ready on its own engine.
class PuzzleFactory {
  public:
	using Launch = std::function<bool(Engine &, std::string &)>;
	~PuzzleFactory() { stop(); }

	void want(Difficulty d, const std::string &theme, const Launch &launch) {
		std::lock_guard<std::mutex> l(mu);
		wantD = d;
		wantT = theme;
		error.clear();
		if (!running) {
			if (th.joinable()) th.join();
			quit = false;
			running = true;
			th = std::thread([this, launch] { run(launch); });
		}
		cv.notify_all();
	}
	std::optional<Puzzle> take(Difficulty d, const std::string &theme) {
		std::lock_guard<std::mutex> l(mu);
		for (size_t i = 0; i < pool.size(); i++)
			if (matches(pool[i], d, theme)) {
				Puzzle p = pool[i];
				pool.erase(pool.begin() + i);
				cv.notify_all();
				return p;
			}
		return std::nullopt;
	}
	std::string lastError() { std::lock_guard<std::mutex> l(mu); return error; }
	int positionsSearched() const { return searched; }
	void stop() {
		{ std::lock_guard<std::mutex> l(mu); quit = true; } // under the lock so the worker cannot miss it
		cv.notify_all();
		if (th.joinable()) th.join();
	}
	static bool matches(const Puzzle &p, Difficulty d, const std::string &theme) {
		return difficultyOf(p.rating) == d && (theme.empty() || theme == "any" || p.hasTheme(theme));
	}

  private:
	std::thread th;
	std::mutex mu;
	std::condition_variable cv;
	std::vector<Puzzle> pool;
	Difficulty wantD = Difficulty::Easy;
	std::string wantT = "any", error;
	std::atomic<bool> quit{false}, running{false};
	std::atomic<int> searched{0};

	int ready() { // caller holds the lock
		int c = 0;
		for (auto &p : pool) if (matches(p, wantD, wantT)) c++;
		return c;
	}
	void run(Launch launch) {
		try {
			Engine e;
			std::string err;
			if (!launch(e, err)) {
				std::lock_guard<std::mutex> l(mu);
				error = err.empty() ? "could not start Stockfish" : err;
				running = false;
				return;
			}
			PuzzleGenerator gen(e, std::random_device{}());
			while (!quit) {
				{
					std::unique_lock<std::mutex> l(mu);
					cv.wait(l, [&] { return quit || ready() < 3; });
				}
				if (quit) break;
				auto p = gen.step();
				searched++;
				if (p) {
					std::lock_guard<std::mutex> l(mu);
					pool.push_back(*p);
					if (pool.size() > 120) pool.erase(pool.begin());
				}
			}
		} catch (const std::exception &ex) {
			std::lock_guard<std::mutex> l(mu);
			error = ex.what();
		}
		running = false;
	}
};

} // namespace ch
