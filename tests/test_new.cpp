// tests for FEN/PGN pasting, the game tree and the puzzle generator
#include <cstdio>
#include "../generator.hpp"
#include "../import.hpp"
#include "../tree.hpp"
using namespace ch;

static int fails = 0;
#define CHECK(x) do { if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
	// ---- import
	CHECK(parseImport("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1").kind == Import::Fen);
	CHECK(parseImport("  FEN: 8/8/8/4k3/8/8/4P3/4K3 w  ").kind == Import::Fen);
	for (const char *bad : {"", "hello", "8/8/8/8/8/8/8/8 w - - 0 1", "4k3/8/8/8/8/8/8/4K2 w - -", "4k3/8/8/8/8/8/8/3KK3 w - -",
	                        "P3k3/8/8/8/8/8/8/4K3 w - -", "4k3/4R3/8/8/8/8/8/4K3 w - -", "4k3/8/8/8/8/8/8/4K3 x - -", "1. e4 e5 2. Qh8", "9/8/8/8/8/8/8/4K3 w"})
		CHECK(parseImport(bad).kind == Import::None);
	auto c = parseImport("r3k3/8/8/8/8/8/8/4K3 w KQkq e6 0 1"); // impossible rights are repaired
	CHECK(c.kind == Import::Fen && c.pos.castle == 8 && c.pos.ep == -1);
	auto g = parseImport("\xEF\xBB\xBF[White \"A\"]\r\n[Black \"B\"]\r\n\r\n1.e4 {hi} e5 (1... c5 2. Nf3) 2.Nf3 $1 2 ... Nc6 3. Bb5 !? a6 1-0\r\n");
	CHECK(g.kind == Import::Pgn && g.game.moves.size() == 6 && g.game.result == "1-0");
	CHECK(parseImport("[SetUp \"1\"]\n[FEN \"4k3/8/8/8/8/8/4P3/4K3 w - - 0 1\"]\n\n1. e4 Kd7 *").game.moves.size() == 2);
	CHECK(parseImport("[FEN \"4k3/4R3/8/8/8/8/8/4K3 w - - 0 1\"]\n\n*").kind == Import::None);

	// ---- tree
	GameTree t;
	t.load(g.game.start, g.game.moves);
	auto main = t.mainLine();
	CHECK(main.size() == 7);
	Move d4;
	CHECK(t.n[main[2]].pos.parseSan("d4", d4));
	int v = t.add(main[2], d4);
	CHECK(!t.n[v].original && t.mainLine() == main && t.add(main[2], d4) == v);
	CHECK(t.branchPoint(v) == main[2] && t.lineThrough(main[2]) == main);
	Move x = t.n[main.back()].pos.legal()[0];
	int after = t.add(main.back(), x); // beyond the end of an imported game
	CHECK(!t.n[after].original && t.mainLine() == main);
	t.erase(v);
	CHECK(!t.alive(v) && t.mainLine() == main && t.n[main[2]].kids.size() == 1);
	t.reset(Position()); // a free board grows its own main line
	Move e4, c4;
	CHECK(Position().parseSan("e4", e4) && Position().parseSan("c4", c4));
	int a = t.add(0, e4), b = t.add(0, c4);
	CHECK(t.n[a].original && !t.n[b].original && t.mainLine().back() == a);

	// ---- generator
	Engine e;
	std::string err;
	if (!e.start(getenv("STOCKFISH") ? getenv("STOCKFISH") : "stockfish", err)) { puts(err.c_str()); return 1; }
	PuzzleGenerator gen(e, 1);
	int made = 0;
	std::set<std::string> ids;
	for (int i = 0; i < 4000 && made < 12; i++) {
		auto p = gen.step();
		if (!p) continue;
		made++;
		CHECK(ids.insert(p->id).second && p->sol.size() % 2 == 1 && !p->themes.empty());
		Position pos;
		CHECK(pos.setFen(p->fen) && checkPosition(pos).empty());
		for (auto &u : p->sol) {
			Move m;
			CHECK(findLegal(pos, u, m));
			if (!findLegal(pos, u, m)) break;
			pos = pos.after(m);
		}
		if (p->hasTheme("mate")) CHECK(pos.inCheck() && pos.legal().empty());
		PuzzleSession s; // solvable through the same code the trainer uses
		s.begin(*p);
		while (!s.solved && s.step < p->sol.size()) {
			Move m;
			if (!findLegal(s.pos, p->sol[s.step], m) || s.submit(m) == PuzzleSession::Wrong) break;
		}
		CHECK(s.solved);
		CHECK(!explainSolution(*p).empty());
		Analysis an = e.analyse(p->fen, 16, 0, 1); // an independent, deeper search agrees
		CHECK(!an.lines.empty() && (an.lines[0].score.mate ? an.lines[0].score.v > 0 : an.lines[0].score.v >= 200));
	}
	CHECK(made == 12);
	printf("new feature tests %s (%d puzzles verified)\n", fails ? "FAILED" : "ok", made);
	return fails ? 1 : 0;
}
