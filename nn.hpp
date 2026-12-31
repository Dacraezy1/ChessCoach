// nn.hpp - a small neural network (pure C++17) that judges WHY a mistake is a mistake.
// It reads facts about the position, the played move and the engine lines, and picks one cause.
// Trained by tools/train_coach.cpp; the weights live in nn_weights.hpp.
#pragma once
#include <array>
#include "tactics.hpp"
#include "uci.hpp"

namespace ch {
namespace nn {

enum Cause { ALLOWED = 0, IGNORED, MISSED, POSITIONAL, NCLASS };
constexpr int NIN = 48, H1 = 48, H2 = 32;
using Input = std::array<float, NIN>;

struct Net {
	float w1[H1][NIN], b1[H1], w2[H2][H1], b2[H2], w3[NCLASS][H2], b3[NCLASS];
	std::array<float, NCLASS> forward(const Input &x, float *h1 = nullptr, float *h2 = nullptr) const {
		float a[H1], c[H2];
		for (int i = 0; i < H1; i++) {
			float s = b1[i];
			for (int j = 0; j < NIN; j++) s += w1[i][j] * x[j];
			a[i] = s > 0 ? s : 0;
		}
		for (int i = 0; i < H2; i++) {
			float s = b2[i];
			for (int j = 0; j < H1; j++) s += w2[i][j] * a[j];
			c[i] = s > 0 ? s : 0;
		}
		std::array<float, NCLASS> o{};
		float mx = -1e30f, sum = 0;
		for (int i = 0; i < NCLASS; i++) {
			float s = b3[i];
			for (int j = 0; j < H2; j++) s += w3[i][j] * c[j];
			o[i] = s;
			mx = std::max(mx, s);
		}
		for (auto &v : o) sum += v = std::exp(v - mx);
		for (auto &v : o) v /= sum;
		if (h1) std::copy(a, a + H1, h1);
		if (h2) std::copy(c, c + H2, h2);
		return o;
	}
};

// material change for `side` once the first moves of a line have been played and exchanges settled
inline int swing(const Position &P, const std::vector<Move> &line, int side) {
	return settledDiff(playSettled(P, line, 3, 8), side) - matDiff(P, side);
}

inline Input features(const Position &P, const Move &m, const std::vector<std::string> &bestPv,
                      const std::vector<std::string> &afterPv, double wpBest, double wpPlayed) {
	Input x{};
	int n = 0;
	auto add = [&](double v) { if (n < NIN) x[n++] = (float)v; };
	const int me = P.stm;
	const Position A = P.after(m), N = asIfToMove(P, 1 - me); // N: what if the mover had passed?
	const int moved = typeOf(P.b[m.from]);

	add(wpBest / 100);
	add(wpPlayed / 100);
	add((wpBest - wpPlayed) / 50);
	add(moved / 6.0);
	add(capturedType(P, m) / 6.0);
	add(A.inCheck());
	add(std::max(-9, std::min(9, see(P, m))) / 5.0);
	add(!P.attackersOf(m.from, 1 - me).empty());
	add(!A.attackersOf(m.to, 1 - me).empty());
	add(!A.attackersOf(m.to, me).empty());

	// the opponent's reply
	Move r;
	const bool hasR = !afterPv.empty() && findLegal(A, afterPv[0], r);
	Move rn;
	const bool before = hasR && findLegal(N, afterPv[0], rn); // was the reply already possible?
	add(hasR);
	add(before);
	add(hasR && capturedType(A, r));
	add(hasR ? capturedType(A, r) / 6.0 : 0);
	add(hasR && r.to == m.to);
	add(hasR && (r.to == m.from || r.from == m.from));
	add(hasR && A.after(r).inCheck());
	add(hasR ? std::max(-9, std::min(9, see(A, r))) / 5.0 : 0);
	add(before ? std::max(-9, std::min(9, see(N, rn))) / 5.0 : 0);
	add(before && N.after(rn).inCheck());
	add(before && capturedType(N, rn));
	add(hasR && !P.attackersOf(r.to, me).empty() && A.attackersOf(r.to, me).empty()); // defender left

	// material along the lines
	std::vector<Move> played{m};
	for (auto &mv : pvMovesOf(A, afterPv)) played.push_back(mv);
	const std::vector<Move> best = pvMovesOf(P, bestPv);
	const int sp = swing(P, played, me), sb = swing(P, best, me);
	const int sn = before ? swing(N, pvMovesOf(N, afterPv), me) : 0;
	add(sp / 5.0);
	add(sb / 5.0);
	add((sb - sp) / 5.0);
	add(sp < 0);
	add(sb > 0);
	add(sn / 5.0);

	// the engine's best move
	Move bm;
	const bool hasB = !bestPv.empty() && findLegal(P, bestPv[0], bm);
	add(hasB && capturedType(P, bm));
	add(hasB && P.after(bm).inCheck());
	add(hasB ? std::max(-9, std::min(9, see(P, bm))) / 5.0 : 0);
	add(hasB && bm.from == m.from);
	add(hasB && hasR && bm.to == r.from);
	add(hasB && hasR && bm.from == r.to);
	add(hasB ? typeOf(P.b[bm.from]) / 6.0 : 0);

	// static threats before and after
	const auto tb = threatsAgainst(P, me), ta = threatsAgainst(A, me);
	int gb = 0, ga = 0, fresh = 0, kept = 0;
	for (auto &t : tb) gb = std::max(gb, t.gain);
	for (auto &t : ta) {
		ga = std::max(ga, t.gain);
		bool old = false;
		for (auto &u : tb) if (u.kind == t.kind && u.target == t.target) old = true;
		(old ? kept : fresh)++;
	}
	add(tb.size() / 3.0);
	add(ta.size() / 3.0);
	add(gb / 9.0);
	add(ga / 9.0);
	add(fresh / 3.0);
	add(kept / 3.0);
	add(P.full / 60.0);
	add(nonPawnMaterial(P) / 62.0);
	add(matDiff(P, me) / 10.0);
	return x;
}

// One extra engine search of the position where the mover "passes" gives a first guess at the cause.
// wn = the mover's winning chance if they had passed; reply = the opponent's best move after the real move.
inline int probeCause(const Position &P, const std::vector<std::string> &bestPv, const std::string &nullBest,
                      const std::string &reply, double wpBest, double wpPlayed, double wn) {
	if (nullBest == reply && wpBest - wn >= 10) return IGNORED;
	if (wn - wpPlayed >= 8) return ALLOWED;
	return swing(P, pvMovesOf(P, bestPv), P.stm) > 0 ? MISSED : POSITIONAL;
}
// inputs 44-47 carry that guess into the network
inline void setProbe(Input &x, int probe) {
	for (int i = 0; i < NCLASS; i++) x[44 + i] = i == probe;
}

// The network may only replace the rules' verdict when the board supports the new claim.
inline bool supported(const Input &x, int cause) {
	const bool loses = x[25] > 0, concrete = loses || x[16] > 0 || x[12] > 0;
	switch (cause) {
	case IGNORED: return x[11] > 0;              // the reply was already possible before the move
	case ALLOWED: return concrete;               // the reply wins material, checks or captures
	case MISSED: return x[26] > 0 && x[23] > x[22]; // the best move really wins material
	default: return !loses;                      // never call a material loss "positional"
	}
}
// Below this probability the network counts as unsure and is ignored (chosen on validation data).
constexpr float MIN_CONFIDENCE = 0.6f;
// The network's answer, or -1 when it is unsure or the board does not support it.
inline int verdict(const Net &net, const Input &x) {
	const auto o = net.forward(x);
	const int c = (int)(std::max_element(o.begin(), o.end()) - o.begin());
	return o[c] >= MIN_CONFIDENCE && supported(x, c) ? c : -1;
}
inline int decide(const Net &net, const Input &x, int ruleCause) {
	const int c = verdict(net, x);
	return c < 0 ? ruleCause : c;
}

} // namespace nn
} // namespace ch
