// drills.hpp - endgames to play out against Stockfish, with a goal that can be checked.
#pragma once
#include <string>
#include <vector>

namespace ch {

struct Drill {
	const char *id, *name, *fen, *goal, *tip;
	bool mustWin; // false: holding the draw is success
};

inline const std::vector<Drill> &endgameDrills() {
	static const std::vector<Drill> d = {
	    {"rooks", "Two rooks vs king (win)", "8/8/8/4k3/8/8/8/R3K2R w - - 0 1", "Checkmate the black king.",
	     "Use the rooks in turns to push the king to the edge (the ladder).", true},
	    {"queen", "King and queen vs king (win)", "8/8/8/4k3/8/8/8/3QK3 w - - 0 1", "Checkmate the black king.",
	     "Shrink the king's space with the queen, then bring your own king. Beware of stalemate.", true},
	    {"rook", "King and rook vs king (win)", "8/8/8/4k3/8/8/8/4K2R w - - 0 1", "Checkmate the black king.",
	     "Put the kings face to face, then check with the rook to drive the enemy back.", true},
	    {"pawn", "King and pawn vs king (win)", "4k3/8/8/8/8/4K3/4P3/8 w - - 0 1", "Promote the pawn and checkmate.",
	     "Your king goes in front of the pawn. Gain the opposition before you push.", true},
	    {"hold", "King vs king and pawn (hold the draw)", "8/8/4k3/8/4PK2/8/8/8 b - - 0 1", "You are Black. Do not let the pawn queen.",
	     "Stay in front of the pawn and take the opposition when the white king advances.", false},
	};
	return d;
}

} // namespace ch
