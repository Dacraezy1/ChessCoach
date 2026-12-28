#include <algorithm>
#include <cassert>
#include <cstdio>
#include "../coach.hpp"
using namespace ch;
// play a game from the start position and list the threat arrows as "e2e4" strings
static std::vector<std::string> after(const std::vector<std::string> &moves) {
	Position p;
	for (auto &u : moves) { Move m; bool ok = findLegal(p, u, m); assert(ok); p = p.after(m); }
	std::vector<std::string> r;
	for (auto &a : threatArrows(p)) r.push_back(sqName(a.first) + sqName(a.second));
	printf("after %s:", moves.empty() ? "start" : moves.back().c_str());
	for (auto &s : r) printf(" %s", s.c_str());
	printf("\n");
	return r;
}
static bool has(const std::vector<std::string> &v, const char *s) { return std::find(v.begin(), v.end(), s) != v.end(); }
int main() {
	assert(after({}).empty());
	assert(has(after({"e2e4", "d7d5"}), "d5e4"));                                  // pawn attacks pawn (defended? no)
	assert(has(after({"e2e4", "e7e5", "d1h5", "b8c6", "f1c4", "g8f6", "h5f7"}), "f7e8")); // check / mate
	assert(has(after({"e2e4", "e7e5", "d1h5", "b8c6", "f1c4"}), "h5f7"));          // mate threat
	assert(has(after({"e2e4", "e7e5", "g1f3"}), "f3e5"));                          // knight attacks loose pawn
	puts("threat tests ok");
}
