// talk.hpp - the short version of a review: what a friendly coach sitting next to you would say.
// Included by coach.hpp after the Review type; everything said here comes from the verified review data.
#pragma once

namespace ch {

struct CoachTalk {
	std::string headline; // one line verdict
	std::string happened; // what the move did, or what goes wrong now
	std::string reason;   // why that is a problem (mistakes only)
	std::string threat;   // what the opponent was already threatening, if the move left it there
	std::string instead;  // the better move (empty when there is nothing to improve)
	std::string remember; // one habit to take away (empty for good moves)
};

inline std::string simpleTip(const std::string &theme) {
	static const std::map<std::string, std::string> T = {
	    {"hung_piece", "Before you let go of a piece, ask: can they just take it?"},
	    {"bad_trade", "Before you capture, count what you get and what they get back."},
	    {"ignored_threat", "After every move they make, ask: what does that piece want to do now?"},
	    {"allowed_tactic", "Before you move, look at every check and capture they will have afterwards."},
	    {"missed_tactic", "Look at your checks and captures first. One of them may win something."},
	    {"missed_mate", "When their king has little room, try every check."},
	    {"allowed_mate", "Before moving something near your king, ask what it was protecting."},
	    {"king_safety", "Castle early and keep the pawns in front of your king at home."},
	    {"opening", "In the opening: bring out your pieces, fight for the centre, then castle."},
	    {"endgame", "In the endgame, bring your king forward and push your passed pawns."},
	    {"conversion", "When you are ahead, stay calm: trade pieces and stop their tricks first."},
	    {"positional", "With nothing to attack, improve your worst piece."}};
	auto it = T.find(theme);
	return it == T.end() ? T.at("positional") : it->second;
}

// "It does X. It also does Y." reads better than one long chain of "and".
inline std::string sentences(const std::vector<std::string> &d, const char *first = "It") {
	std::string s;
	for (size_t i = 0; i < d.size() && i < 2; i++) s += (i ? " It also " : std::string(first) + " ") + d[i] + ".";
	return s;
}

inline CoachTalk coachTalk(const Review &r, const Voice &v) {
	CoachTalk t;
	const Position &P = r.before;
	const Position A = P.after(r.m);
	const bool you = v.you;
	const std::string &c = r.cls;
	const bool mate = A.inCheck() && A.legal().empty();
	const std::string by = you ? "" : " by " + v.S;

	if (mate) t.headline = you ? "Checkmate - you won. Well played!" : "Checkmate by " + v.S + ".";
	else if (r.onlyLegal) t.headline = "That was the only move allowed here.";
	else if (c == CLS_BLUNDER) t.headline = "That is a big mistake" + by + ".";
	else if (c == CLS_MISTAKE) t.headline = "That is a mistake" + by + ".";
	else if (c == CLS_MISS) t.headline = v.S + " missed a great chance.";
	else if (c == CLS_INACC) t.headline = "Not terrible, but there was something better.";
	else if (c == CLS_GOOD) t.headline = "Good move.";
	else if (c == CLS_EXCELLENT) t.headline = "Very good move.";
	else if (c == CLS_BOOK) t.headline = "A normal, well-known opening move.";
	else if (c == CLS_GREAT) t.headline = "Great move! It was the one move that really works.";
	else if (c == CLS_BRILLIANT) t.headline = "Brilliant! " + v.S + (you ? " give" : " gives") + " something up on purpose, and it works.";
	else t.headline = "Perfect - that is the best move.";

	const int reader = you ? r.mover : -1;
	Move reply;
	const bool haveReply = !r.afterPv.empty() && findLegal(A, r.afterPv[0], reply);

	if (isBadCls(c)) {
		if (r.theme == "missed_mate") {
			t.happened = v.S + " could have forced checkmate. ";
			t.happened += r.sBest.v == 1 ? "It was just one move away." : "It takes " + std::to_string(r.sBest.v) + " moves, and they cannot stop it.";
		} else if (r.theme == "missed_tactic") {
			t.happened = "There was a chance to win material, and this move lets it go.";
		} else {
			const bool concrete = r.theme == "hung_piece" || r.theme == "bad_trade" || r.theme == "allowed_tactic" || r.theme == "ignored_threat" || r.theme == "allowed_mate";
			if (concrete) {
				t.happened = r.summary;
				if (haveReply) t.happened += std::string(" ") + (you ? "They can now play " : v.O + " can now play ") + sayMove(A, reply) + ".";
			} else
				t.happened = "Nothing is lost right away, but there was a clearly stronger move.";
		}
		const std::string before = chanceWords(r.wpBest), now = chanceWords(r.wpPlayed);
		if (before != now) t.happened += " In short: " + (you ? std::string("you were ") : v.S + " was ") + before + ", and now " + (you ? "you are " : v.S + " is ") + now + ".";
		if (r.theme == "ignored_threat" && !r.cause.empty()) t.happened += " " + r.cause;
	} else {
		auto d = describeMove(P, r.m);
		if (mate) t.happened = "The king is attacked and has no way out.";
		else if (!d.empty()) t.happened = sentences(d);
		else if (c == CLS_BOOK && !r.openingName.empty()) t.happened = "You are following the " + r.openingName + ".";
		else t.happened = "A sensible move that does not give the opponent anything.";
		if (c == CLS_BRILLIANT && !r.special.empty()) t.happened = r.special;
	}

	Move best;
	// a better move is only worth interrupting for when the one played was a real slip
	if (isBadCls(c) && !r.isBest && !r.best.null() && findLegal(P, r.best.uci(), best)) {
		auto d = describeMove(P, best);
		const Position B = P.after(best);
		if (B.inCheck() && B.legal().empty()) d.clear(); // "checkmate" is already in the move's name
		t.instead = sayMove(P, best);
		t.instead[0] = (char)std::toupper((unsigned char)t.instead[0]);
		t.instead += d.empty() ? "." : ". " + sentences(d);
		if (r.bestPv.size() > 1) t.instead += " For example: " + sayLine(P, r.bestPv, 3, reader);
	}
	if (isBadCls(c)) {
		t.remember = simpleTip(r.theme);
		// Why: reuse the checked reasons. Beginners get one, others two, advanced players three.
		const size_t most = v.lvl == Level::Beginner ? 1 : v.lvl == Level::Intermediate ? 2 : 3;
		size_t n = 0;
		if (r.theme == "missed_tactic") t.reason = r.summary; // names the move and what it wins
		for (auto &s : r.why) {
			if (r.theme == "missed_tactic" || n >= most) break;
			if (s == r.cause) continue;
			// intermediate and beginner text stays free of raw move lists
			if (v.lvl != Level::Advanced && s.rfind("Here is the idea: ", 0) == 0) continue;
			t.reason += (n++ ? " " : "") + s;
		}
		// The threat: only one that existed before the move and that Stockfish's reply actually carries out.
		// (A static threat alone can be wrong, for example when the move pins the attacker.)
		for (auto &u : threatsAgainst(P, r.mover)) {
			if (r.afterPv.empty() || r.afterPv[0] != u.m.uci()) continue;
			t.threat = std::string("Even before this move, ") + (you ? "your opponent" : v.O) + " was threatening " + u.what + ", and the move did not stop it.";
			break;
		}
		if (v.lvl == Level::Advanced && !r.bestPv.empty())
			t.instead += (t.instead.empty() ? "" : " ") + std::string("Line to calculate: ") + pvLine(P, r.bestPv, 8) + ".";
	}
	return t;
}

} // namespace ch
