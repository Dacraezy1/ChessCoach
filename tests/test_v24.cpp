// v2.4 tests: rules and PGN fixes, crash-safe progress, mastery, engine failure handling,
// and (with Stockfish) verification that the lesson challenges and endgame drills are correct.
#include <cstdio>
#include <fstream>
#include <iostream>

#include "../drills.hpp"
#include "../import.hpp"
#include "../mastery.hpp"

using namespace ch;
static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { fails++; std::cerr << "FAIL: " << msg << "\n"; } } while (0)

static void rules() {
	Game g;
	std::string err;
	CHECK(parsePgn("1. e4 e5 2. Nf3 Nc6 3. Bc4 Bc5 4. 0-0 Nf6 *", g, err) && g.moves.size() == 8, "castling written with zeros: " + err);
	Game b;
	CHECK(parsePgn("\xEF\xBB\xBF[White \"A\"]\n\n1. d4 d5 *", b, err) && b.tags["White"] == "A" && b.moves.size() == 2, "byte order mark");
	Game c;
	CHECK(parsePgn("[White \"A\"]\n\n1. e4 {a comment\n[%clk 0:09:59]} e5 2. Nf3 *", c, err) && c.moves.size() == 3, "wrapped clock comment: " + err);
	Position p;
	CHECK(p.setFen("4k3/8/8/8/8/8/4P3/4K3 w - e6 0 1") && p.ep == -1, "impossible en-passant square is ignored");

	std::vector<Position> h{Position()};
	for (const char *u : {"g1f3", "g8f6", "f3g1", "f6g8", "g1f3", "g8f6", "f3g1", "f6g8"}) {
		CHECK(gameStatus(h) == Status::Ongoing, "no early repetition");
		Move m;
		CHECK(findLegal(h.back(), u, m), "shuffle move");
		h.push_back(h.back().after(m));
	}
	CHECK(gameStatus(h) == Status::Repetition, "threefold repetition");
}

static void storage() {
	const std::string path = "tests/bin/progress_v24.txt";
	std::remove(path.c_str());
	std::remove((path + ".bak").c_str());
	Progress a;
	a.path = path;
	a.recordLesson("b1-board");
	a.recordMastery("b1-board#5", 60);
	a.recordMastery("b1-board#5", 30); // the best score is kept
	CHECK(a.save(), "first save");
	a.recordLesson("b2-values");
	CHECK(a.save() && a.save(), "saving over an existing file works");
	Progress b;
	CHECK(b.load(path) && b.lessonsDone.size() == 2 && b.bestScore("b1-board#5") == 60 && !b.recovered, "round trip");
	{ std::ofstream f(path); f << "garbage"; }
	Progress c;
	CHECK(c.load(path) && c.recovered && c.lessonsDone.size() == 2, "a damaged file falls back to the backup");
	{ std::ofstream f(path); f << "rating\t1200\t0\t0\nfuture\tthing\n"; }
	Progress d;
	d.load(path);
	d.save();
	Progress e;
	e.load(path);
	CHECK(e.unknown.size() == 1 && e.puzzleRating == 1200, "lines from newer versions survive");

	Progress g;
	GameRecord r;
	r.white = "A"; r.black = "B"; r.moves = 10; r.id = "1";
	g.recordGame(r);
	r.id = "2";
	g.recordGame(r);
	g.recordGame(r);
	CHECK(g.games.size() == 2, "different games are not merged, the same game is");
}

static void mastery() {
	Progress p;
	const Lesson *l = findLesson("b8-forks");
	CHECK(l != nullptr, "lesson exists");
	if (!l) return;
	CHECK(lessonMastery(p, *l).stage == Stage::New, "new lesson");
	for (size_t i = 0; i < l->pages.size(); i++)
		if (l->pages[i].graded()) p.recordMastery(pageKey(l->id, i), 90);
	LessonMastery m = lessonMastery(p, *l);
	CHECK(m.stage == Stage::Mastered && m.score == 90 && !m.reviewDue, "mastered");
	CHECK(lessonMastery(p, *l, (long)std::time(nullptr) + 30L * 24 * 3600).reviewDue, "review comes due");
}

static void engine(const std::string &path) {
	std::string err;
#ifndef _WIN32
	{
		Engine notAnEngine;
		notAnEngine.handshakeMs = 700;
		CHECK(!notAnEngine.start("cat", err), "a program that is not an engine is rejected instead of hanging");
		CHECK(!notAnEngine.start("/no/such/engine", err), "missing binary");
	}
#endif
	if (path.empty()) return;
	Engine e;
	CHECK(e.start(path, err), "Stockfish starts: " + err);
	if (!e.alive()) return;
	e.send("quit");
	bool threw = false;
	try { e.analyse(Position().fen(), 6, 0, 1); } catch (const std::exception &) { threw = true; }
	CHECK(threw && !e.alive(), "a dead engine is reported");
	CHECK(e.start(path, err) && !e.analyse(Position().fen(), 6, 0, 1).best.empty(), "and can be restarted");

	int checked = 0;
	for (auto &l : allLessons())
		for (auto &pg : l.pages) {
			if (pg.kind != LPage::Challenge) continue;
			Position pos;
			pos.setFen(pg.fen);
			for (size_t i = 0; i < pg.sol.size(); i++) {
				Move m;
				if (!findLegal(pos, pg.sol[i], m)) { CHECK(false, "illegal " + pg.sol[i] + " " + pg.title); break; }
				Position after = pos.after(m);
				if (i % 2 == 0 && !after.legal().empty()) {
					Analysis best = e.analyse(pos.fen(), 14, 0, 1), mine = e.analyse(after.fen(), 14, 0, 1);
					double loss = winPct(best.lines[0].score) - winPct(mine.lines[0].score.neg());
					CHECK(loss <= 8.0, pg.title + ": " + pos.san(m) + " loses " + std::to_string(loss) + "%");
					checked++;
				}
				pos = after;
			}
		}
	for (auto &d : endgameDrills()) {
		Position pos;
		CHECK(pos.setFen(d.fen) && checkPosition(pos).empty(), std::string("drill FEN ") + d.id);
		double wp = winPct(e.analyse(pos.fen(), 22, 0, 1).lines[0].score);
		if (d.mustWin) CHECK(wp > 80, std::string("drill is winning: ") + d.id + " " + std::to_string(wp));
		else CHECK(wp > 40 && wp < 60, std::string("drill is drawn: ") + d.id + " " + std::to_string(wp));
	}
	std::cout << "engine verified " << checked << " challenge moves and " << endgameDrills().size() << " drills\n";
}

int main(int argc, char **argv) {
	bool noEngine = argc > 1 && std::string(argv[1]) == "--no-engine";
	const char *sf = std::getenv("STOCKFISH");
	rules();
	storage();
	mastery();
	engine(noEngine ? "" : sf && *sf ? sf : "stockfish");
	if (fails) { std::cerr << fails << " v2.4 test(s) failed\n"; return 1; }
	std::cout << "v2.4 tests ok\n";
	return 0;
}
