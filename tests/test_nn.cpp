// engine-free checks of the neural network
#include <cassert>
#include <cstdio>
#include "../coach.hpp"
using namespace ch;
int main() {
	nn::Input x{};
	double sum = 0;
	for (float p : nn::trained().forward(x)) sum += p;
	assert(std::fabs(sum - 1) < 1e-4);
	assert(!nn::supported(x, nn::IGNORED) && !nn::supported(x, nn::ALLOWED) && !nn::supported(x, nn::MISSED));
	x[25] = 1; // material is lost: never "positional"
	assert(!nn::supported(x, nn::POSITIONAL) && nn::supported(x, nn::ALLOWED));
	nn::setProbe(x, nn::MISSED);
	assert(x[44 + nn::MISSED] == 1 && x[44] == 0);
	// an unsure network is ignored and the rules keep their verdict
	static const nn::Net flat{}; // all zeros: every cause gets 25%
	assert(nn::verdict(flat, x) == -1 && nn::decide(flat, x, nn::ALLOWED) == nn::ALLOWED);
	// the short explanation of a hung queen says why, for every level
	Position P;
	P.setFen("4k3/8/8/4p3/8/8/8/3QK3 w - - 0 1");
	Move m;
	assert(findLegal(P, "d1d4", m));
	Analysis before, after;
	Line b, a;
	b.pv = {"d1d2"};
	a.pv = {"e5d4"};
	a.score.v = 800;
	before.lines = {b};
	after.lines = {a};
	for (Level l : {Level::Beginner, Level::Intermediate, Level::Advanced}) {
		const Review r = reviewMove(P, m, before, after, Voice::youV(l));
		assert(isBadCls(r.cls) && !r.reason.empty() && !r.instead.empty() && !r.remember.empty());
		assert((r.instead.find("Line to calculate") != std::string::npos) == (l == Level::Advanced));
	}
	// a threat is only mentioned when the engine's reply really carries it out
	P.setFen("4k3/8/8/3p4/4N3/8/8/4K2R w - - 0 1"); // Black threatens dxe4
	assert(findLegal(P, "h1h2", m));
	b.pv = {"e4c3"};
	before.lines = {b};
	for (const char *reply : {"d5e4", "e8d7"}) {
		a.pv = {reply};
		a.score.v = 500;
		after.lines = {a};
		const Review r = reviewMove(P, m, before, after, Voice::youV());
		assert(isBadCls(r.cls) && r.threat.empty() == (std::string(reply) != "d5e4"));
	}
	puts("nn tests passed");
}
