// train_coach: build labelled mistakes with Stockfish and train the network in nn.hpp.
//   train_coach gen <seed> <seconds> <data.txt> [stockfish]
//   train_coach train <test.txt> <nn_weights.hpp> <train.txt>...
//   train_coach eval <data.txt>
// Labels come from deeper "what if" searches (what if the player had passed?),
// not from the hand-written rules, so the two can be compared fairly.
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <cstring>
#include <set>
#include "../coach.hpp"
#include "../nn.hpp"
using namespace ch;

static int ruleClass(const std::string &t) {
	if (t == "hung_piece" || t == "bad_trade" || t == "allowed_tactic") return nn::ALLOWED;
	if (t == "ignored_threat") return nn::IGNORED;
	if (t == "missed_tactic") return nn::MISSED;
	return nn::POSITIONAL;
}

static int generate(unsigned seed, int seconds, const std::string &out, const std::string &path) {
	Engine e;
	std::string err;
	if (!e.start(path, err)) { std::cerr << err << "\n"; return 1; }
	std::mt19937 rng(seed);
	std::ofstream f(out, std::ios::app);
	auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
	int count = 0;
	unsigned long game = seed * 100000ul;
	while (std::chrono::steady_clock::now() < end) {
		Position P;
		P.setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
		e.newGame();
		game++;
		for (int ply = 0; ply < 100 && std::chrono::steady_clock::now() < end; ply++) {
			auto legal = P.legal();
			if (legal.empty() || P.insufficient() || P.half >= 80) break;
			Analysis a = e.analyse(P.fen(), 8, 0, 4);
			if (a.lines.empty() || a.lines[0].pv.empty()) break;
			Move m;
			int roll = rng() % 100;
			if (ply < 6) roll = 60;
			if (roll < 22) m = legal[rng() % legal.size()];
			else if (!findLegal(P, a.lines[roll < 55 ? 0 : rng() % a.lines.size()].pv[0], m)) m = legal[0];
			Position A = P.after(m);
			if (ply >= 6 && !P.inCheck() && !A.legal().empty()) {
				Analysis b = e.analyse(P.fen(), 10, 0, 3), c = e.analyse(A.fen(), 10, 0, 3);
				if (!b.lines.empty() && !c.lines.empty() && !b.lines[0].pv.empty() && !c.lines[0].pv.empty()) {
					double wb = winPct(b.lines[0].score), wp = winPct(c.lines[0].score.neg());
					bool mates = b.lines[0].score.mate || c.lines[0].score.mate;
					if (!mates && wb - wp >= 10) {
						// ---- the oracle: deeper searches, including a null move
						Position N = asIfToMove(P, 1 - P.stm);
						Analysis db = e.analyse(P.fen(), 13, 0, 1), dp = e.analyse(A.fen(), 13, 0, 1), dn = e.analyse(N.fen(), 13, 0, 1);
						if (!db.lines.empty() && !dp.lines.empty() && !dn.lines.empty() && !dp.lines[0].pv.empty() && !dn.lines[0].pv.empty() && !db.lines[0].pv.empty()) {
							double W = winPct(db.lines[0].score), Wp = winPct(dp.lines[0].score.neg()), Wn = 100 - winPct(dn.lines[0].score);
							if (W - Wp >= 10) {
								auto played = pvMovesOf(A, dp.lines[0].pv);
								played.insert(played.begin(), m);
								int sp = nn::swing(P, played, P.stm), sb = nn::swing(P, pvMovesOf(P, db.lines[0].pv), P.stm);
								Move rep;
								bool concrete = findLegal(A, dp.lines[0].pv[0], rep) && (sp < 0 || A.after(rep).inCheck() || capturedType(A, rep));
								int y;
								if (dn.lines[0].pv[0] == dp.lines[0].pv[0] && W - Wn >= 10) y = nn::IGNORED;
								else if (Wn - Wp >= 8) y = concrete ? nn::ALLOWED : nn::POSITIONAL;
								else y = sb > 0 ? nn::MISSED : nn::POSITIONAL;
								Voice v;
								Review r = reviewMove(P, m, b, c, v);
								// cheap one-search probe, for an honest second baseline
								Analysis sn = e.analyse(N.fen(), 10, 0, 1);
								int probe = nn::POSITIONAL;
								if (!sn.lines.empty() && !sn.lines[0].pv.empty())
									probe = nn::probeCause(P, b.lines[0].pv, sn.lines[0].pv[0], c.lines[0].pv[0], wb, wp, 100 - winPct(sn.lines[0].score));
								auto x = nn::features(P, m, b.lines[0].pv, c.lines[0].pv, wb, wp);
								nn::setProbe(x, probe);
								// position + move identifies a sample, so train and test can be checked for overlap
								const std::string fen = P.fen();
								const size_t key = std::hash<std::string>{}(fen.substr(0, fen.rfind(' ', fen.rfind(' ') - 1)) + m.uci());
								f << y << ' ' << ruleClass(r.theme) << ' ' << probe << ' ' << game << ' ' << key << ' ' << W << ' ' << Wp << ' ' << Wn;
								for (float z : x) f << ' ' << z;
								// raw inputs after a tab, so features can be changed later without generating again
								f << '\t' << fen << '|' << m.uci() << '|';
								for (auto &u : b.lines[0].pv) f << u << ' ';
								f << '|';
								for (auto &u : c.lines[0].pv) f << u << ' ';
								f << '|';
								if (!sn.lines.empty())
									for (auto &u : sn.lines[0].pv) f << u << ' ';
								f << '|' << wb << '|' << wp << '|' << (sn.lines.empty() ? -1 : 100 - winPct(sn.lines[0].score));
								f << std::endl; // flushed, so an interrupted run keeps what it made
								count++;
							}
						}
					}
				}
			}
			P = A;
		}
	}
	std::cout << out << ": " << count << " samples\n";
	return 0;
}

struct Sample {
	nn::Input x;
	int y, rule, probe;
	unsigned long game;
	size_t key;
	double W, Wp, Wn; // deep-search winning chances behind the label (never a network input)
};
static std::vector<Sample> load(const std::string &p) {
	std::ifstream f(p);
	std::vector<Sample> v;
	Sample s;
	while (f >> s.y >> s.rule >> s.probe >> s.game >> s.key >> s.W >> s.Wp >> s.Wn) {
		for (float &z : s.x) f >> z;
		f.ignore(1 << 20, '\n'); // the raw fields
		v.push_back(s);
	}
	return v;
}

static void report(const char *name, const std::vector<Sample> &t, const std::function<int(const Sample &)> &pred) {
	int ok = 0, tp[4] = {}, np[4] = {}, ny[4] = {};
	for (auto &s : t) {
		int p = pred(s);
		ok += p == s.y; np[p]++; ny[s.y]++; tp[p] += p == s.y;
	}
	double f1 = 0;
	for (int i = 0; i < 4; i++) f1 += 2.0 * tp[i] / std::max(1, np[i] + ny[i]) / 4;
	printf("\n%-18s accuracy %.1f%%  macro-F1 %.3f  (%zu positions)\n", name, 100.0 * ok / t.size(), f1, t.size());
	static const char *N[] = {"allowed", "ignored", "missed", "positional"};
	for (int i = 0; i < 4; i++) {
		printf("  %-11s precision %.3f  recall %.3f  | ", N[i], (double)tp[i] / std::max(1, np[i]), (double)tp[i] / std::max(1, ny[i]));
		for (int j = 0; j < 4; j++) {
			int k = 0;
			for (auto &s : t) k += s.y == i && pred(s) == j;
			printf("%5d", k);
		}
		printf("\n");
	}
}

// score the built-in weights on the games that were held out (game number ending in 0 or 1)
static int evaluate(const std::string &file) {
	std::vector<Sample> te;
	std::set<size_t> seen;
	for (auto &s : load(file))
		if (s.game % 10 < 2 && seen.insert(s.key).second) te.push_back(s);
	if (te.empty()) return 1;
	report("old rules", te, [](const Sample &s) { return s.rule; });
	report("network", te, [](const Sample &s) {
		auto o = nn::trained().forward(s.x);
		return (int)(std::max_element(o.begin(), o.end()) - o.begin());
	});
	report("shipped (guarded)", te, [](const Sample &s) { return nn::decide(nn::trained(), s.x, s.rule); });
	return 0;
}

static int train(const std::string &testFile, const std::string &out, const std::vector<std::string> &files) {
	std::vector<Sample> tr, te = load(testFile);
	for (auto &p : files) for (auto &s : load(p)) tr.push_back(s);
	if (tr.empty() || te.empty()) return 1;
	// no position may be in both sets, and whole games go to validation
	std::set<size_t> seen;
	for (auto &s : te) seen.insert(s.key);
	std::vector<Sample> val, fit;
	for (auto &s : tr)
		if (seen.insert(s.key).second) (s.game % 10 == 2 ? val : fit).push_back(s);
	tr = fit;
	if (tr.empty() || val.empty()) return 1;
	std::mt19937 rng(7);
	std::shuffle(tr.begin(), tr.end(), rng);
	printf("train %zu  validation %zu  test %zu\n", tr.size(), val.size(), te.size());

	static nn::Net net, g, mo, ve, bestNet;
	const int NP = sizeof(nn::Net) / sizeof(float);
	float *w = &net.w1[0][0], *gw = &g.w1[0][0], *m = &mo.w1[0][0], *q = &ve.w1[0][0];
	std::normal_distribution<float> nd(0, 1);
	for (int i = 0; i < nn::H1; i++) for (float &v : net.w1[i]) v = nd(rng) * std::sqrt(2.f / nn::NIN);
	for (int i = 0; i < nn::H2; i++) for (float &v : net.w2[i]) v = nd(rng) * std::sqrt(2.f / nn::H1);
	for (int i = 0; i < 4; i++) for (float &v : net.w3[i]) v = nd(rng) * std::sqrt(1.f / nn::H2);
	auto loss = [&](const std::vector<Sample> &d) {
		double l = 0;
		for (auto &s : d) l -= std::log(net.forward(s.x)[s.y] + 1e-9);
		return l / d.size();
	};
	double best = 1e9;
	long step = 0;
	for (int ep = 0; ep < 80; ep++) {
		std::shuffle(tr.begin(), tr.end(), rng);
		for (size_t at = 0; at < tr.size(); at += 64) {
			std::fill(gw, gw + NP, 0.f);
			size_t end = std::min(tr.size(), at + 64);
			for (size_t k = at; k < end; k++) {
				const Sample &s = tr[k];
				float a[nn::H1], c[nn::H2], d2[nn::H2] = {}, d1[nn::H1] = {};
				auto o = net.forward(s.x, a, c);
				for (int i = 0; i < 4; i++) {
					float d = o[i] - (i == s.y);
					g.b3[i] += d;
					for (int j = 0; j < nn::H2; j++) { g.w3[i][j] += d * c[j]; d2[j] += d * net.w3[i][j]; }
				}
				for (int i = 0; i < nn::H2; i++) {
					if (c[i] <= 0) continue;
					g.b2[i] += d2[i];
					for (int j = 0; j < nn::H1; j++) { g.w2[i][j] += d2[i] * a[j]; d1[j] += d2[i] * net.w2[i][j]; }
				}
				for (int i = 0; i < nn::H1; i++) {
					if (a[i] <= 0) continue;
					g.b1[i] += d1[i];
					for (int j = 0; j < nn::NIN; j++) g.w1[i][j] += d1[i] * s.x[j];
				}
			}
			step++;
			double c1 = 1 - std::pow(0.9, step), c2 = 1 - std::pow(0.999, step);
			for (int i = 0; i < NP; i++) {
				float gr = gw[i] / (end - at) + 0.001f * w[i];
				m[i] = 0.9f * m[i] + 0.1f * gr;
				q[i] = 0.999f * q[i] + 0.001f * gr * gr;
				w[i] -= 0.002f * (m[i] / c1) / (std::sqrt(q[i] / c2) + 1e-8);
			}
		}
		double l = loss(val);
		if (l < best) { best = l; bestNet = net; }
	}
	net = bestNet;
	report("old rules", te, [](const Sample &s) { return s.rule; });
	report("neural network", te, [](const Sample &s) {
		auto o = net.forward(s.x);
		return (int)(std::max_element(o.begin(), o.end()) - o.begin());
	});
	report("shallow probe", te, [](const Sample &s) { return s.probe; });
	report("shipped (guarded)", te, [](const Sample &s) { return nn::decide(net, s.x, s.rule); });
	std::ofstream f(out);
	f << "// Generated by tools/train_coach.cpp - do not edit.\n#pragma once\n#include <cstring>\n#include \"nn.hpp\"\nnamespace ch { namespace nn {\ninline const float WEIGHTS[] = {\n";
	for (int i = 0; i < NP; i++) {
		char b[32];
		snprintf(b, sizeof b, "%.6ef,", w[i]);
		f << b << (i % 8 == 7 ? "\n" : "");
	}
	f << "};\nstatic_assert(sizeof(WEIGHTS) == sizeof(Net), \"retrain: network shape changed\");\n";
	f << "inline const Net &trained() {\n\tstatic const Net n = [] { Net t; std::memcpy(&t, WEIGHTS, sizeof t); return t; }();\n\treturn n;\n}\n}} // namespace ch::nn\n";
	return 0;
}

int main(int argc, char **argv) {
	if (argc >= 5 && std::string(argv[1]) == "gen")
		return generate(std::stoul(argv[2]), std::stoi(argv[3]), argv[4], argc > 5 ? argv[5] : "stockfish");
	if (argc == 3 && std::string(argv[1]) == "eval") return evaluate(argv[2]);
	if (argc >= 5 && std::string(argv[1]) == "train") return train(argv[2], argv[3], {argv + 4, argv + argc});
	std::cerr << "usage: train_coach gen|train ...\n";
	return 1;
}
