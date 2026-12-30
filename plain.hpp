// plain.hpp - everyday language: moves, lines and winning chances said the way a person would say them.
#pragma once
#include "tactics.hpp"

namespace ch {

// "knight to f3 (Nf3)", "bishop takes the knight on c6 (Bxc6)", "castle on the king's side (O-O)"
inline std::string sayMove(const Position &P, const Move &m) {
	const std::string san = P.san(m);
	const int t = typeOf(P.b[m.from]), cap = capturedType(P, m);
	std::string s;
	if (isCastle(P, m)) s = m.to > m.from ? "castle on the king's side" : "castle on the queen's side";
	else if (cap) s = std::string(pieceName(t)) + " takes the " + pieceName(cap) + " on " + sqName(m.to);
	else s = std::string(pieceName(t)) + " to " + sqName(m.to);
	if (m.promo) s += std::string(", becoming a ") + pieceName(m.promo);
	const Position A = P.after(m);
	if (A.inCheck()) s += A.legal().empty() ? ", checkmate" : ", with check";
	return s + " (" + san + ")";
}

// Walks through a line in sentences. `you` is the reader's colour, or -1 to name the colours.
inline std::string sayLine(Position p, const std::vector<std::string> &pv, size_t plies, int you) {
	std::string out;
	for (size_t i = 0; i < pv.size() && i < plies; i++) {
		Move m;
		if (!findLegal(p, pv[i], m)) break;
		const std::string who = you < 0 ? colorName(p.stm) : (p.stm == you ? std::string("you") : std::string("they"));
		const bool s = you < 0; // "White plays" but "they play"
		std::string verb = i == 0 ? (s ? " plays " : " play ") : (i == 1 ? (s ? " answers with " : " answer with ") : (s ? " plays " : " play "));
		out += (i == 0 ? "" : (i == 1 ? ", " : ", then ")) + who + verb + sayMove(p, m);
		p = p.after(m);
	}
	if (out.empty()) return out;
	out[0] = (char)std::toupper((unsigned char)out[0]);
	return out + ".";
}

// how good a side's position is, from its winning chance in percent
inline std::string chanceWords(double wp) {
	if (wp >= 90) return "completely winning";
	if (wp >= 75) return "winning";
	if (wp >= 60) return "better";
	if (wp > 40) return "about even";
	if (wp > 25) return "worse";
	if (wp > 10) return "in serious trouble";
	return "almost lost";
}

} // namespace ch
