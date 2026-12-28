# Chess Coach 2.0

A chess coach that **teaches** instead of just printing engine numbers. It uses Stockfish for analysis and your own
rules engine for explanations, and every claim it makes (a piece "hangs", a move "sacrifices", a threat exists) is
verified by static exchange evaluation or by replaying the engine's line - nothing is guessed.

* `chesscoach-gui` - Qt6 app: Play & Review, Learn, Train, Quiz, Ask the Coach, Progress
* `chesscoach` - terminal version of the same coach (`analyze`, `play`, `pos`, `ask`, `puzzle`, `lessons`, `progress`)

## Stockfish (required)
Arch Linux, from the AUR: `yay -S stockfish` or `yay -S stockfish-git`
Debian/Ubuntu: `sudo apt install stockfish` · Fedora: `sudo dnf install stockfish`
Windows: download from https://stockfishchess.org/download/ and put it, renamed to `stockfish.exe`, next to `chesscoach-gui.exe`.

## Downloads
The Releases page has `.deb` (Ubuntu 24.04+), `.rpm` (Fedora), AppImage, `.tar.gz`, `.tar.zst` and a Windows 10/11 x64 zip with `chesscoach-gui.exe` (unzip the whole folder).
The tarballs use your system's Qt 6. Build from source: install `qt6-base` (Arch), then `make && sudo make install`.
To release: `git tag v2.3.0 && git push origin v2.3.0`.

## AI Coach (Gemini, optional)

Press **AI Coach** beside the board, or **Explain this move with AI** in a review. Create a free key at
https://aistudio.google.com/apikey and enter it under **API key / model** (or set `GEMINI_API_KEY`). The saved key is plain
text in the app's config file, readable only by you. Default model `gemini-3.8-flash`, falling back to
`gemini-3.5-flash-lite` when rate limited. Positions and questions go to Google, and free-tier data may be used to improve
its products. Stockfish supplies the facts; the AI wording can still be wrong, so trust the engine lines if they differ.

## Board drawings

Right-drag draws an arrow, right-click circles a square (Shift red, Ctrl blue, Alt yellow arrows). Repeat to remove; left-click clears.

## Build (Arch Linux)

```sh
sudo pacman -S gcc make qt6-base pkgconf
git clone https://github.com/official-stockfish/Stockfish && cd Stockfish/src && make -j profile-build ARCH=x86-64-modern && cd ../..
make                      # builds chesscoach-gui and chesscoach
make test                 # rules/perft, content, parser and engine-backed accuracy tests
sudo make install
```
Tell the coach where Stockfish is with `--engine /path/to/stockfish`, `$STOCKFISH`, or Engine -> Settings in the GUI
(it also finds `stockfish` in `$PATH` and `~/Stockfish/src/stockfish`). No Qt `moc` step is needed.

## Bringing in positions and games

**Paste FEN / PGN** (or Ctrl+V on the Play page) takes either; it tells you what it found, or what is wrong, before loading.
**Open file** (Ctrl+O) shows the file in the same box. Illegal positions are refused.

## Exploring alternatives

An imported game is never changed. Any other move starts a side line, shown indented in the move list and explained like
any move. **Return to game** (Esc) jumps back to where you left; Left/Right step through the line you are on, and from an
original move, Right always follows the original game. **Delete variation** removes a side line. Undo cannot remove
original moves. Saving/exporting a PGN writes the original game only; side lines are not saved, and variations inside an
imported PGN are not loaded.

## Endless puzzles

Train -> **Endless: freshly generated**, then Easy / Medium / Hard. Puzzles come from engine self-play on a second
Stockfish process and each is verified to have one clearly winning first move. Easy ones appear in seconds; medium and
hard, or a specific theme, take longer. Difficulty is an estimate, not a measured rating.

## Move classifications

Computed from the drop in your win probability against the engine's best line (same idea as Lichess/chess.com):

| Label | Meaning |
|---|---|
| **Brilliant !!** | A *real* sacrifice (at least 3 points given up and not regained along the engine's line, or 2 points when it leads to mate), that is the engine's top choice (within 1.5%), leaves you at least equal, is not a recapture, and is not a trivial mate-in-1. Candidates are **re-verified at greater depth** before being awarded. |
| **Great !** | The only move that holds the balance or the win: the runner-up is at least 20% worse *and* two evaluation bands lower (e.g. winning -> equal). Never for recaptures, mate-in-1 or positions with 2 legal moves. |
| **Best** | The engine's first choice (or equal to it). |
| **Excellent / Good** | Lose less than 2% / 5% win chance. |
| **Book** | A known theory move (position-based, so transpositions are recognised; 1,190+ positions). |
| **Inaccuracy / Mistake / Blunder** | Lose 5-10% / 10-15% / more than 15%. A move that keeps a clearly winning position is capped one step ("still winning, but less cleanly"). Missing a forced mate is at least an inaccuracy. |

## What the coach explains

* **What happened, why it matters, what to do instead** - with the engine's line and the better move's idea.
* **Threats**: what the opponent was threatening before your move, and what they threaten after it.
* **Why a move is brilliant or great**, including the evidence (the sacrificed piece, the mating line, the runner-up's evaluation).
* **Alternatives**: other good moves with their ideas; click to preview any line on the board.
* **Opening theory**: opening name, its ideas and, if you left theory, what the main line played.
* **Step by step**: how a mistake gets punished and how the better line works, ply by ply, a side-by-side comparison
  with the better move, and the underlying idea with how to spot it.
* **Coach level** (toolbar): *Beginner* uses plain words and definitions and no numbers; *Intermediate* adds concepts and pawn-unit evaluations; *Advanced* is concise and engine-oriented.
* **A thinking prompt** after every mistake ("What can my opponent capture after this move?") - the aim is to teach you to find it yourself.

## Learning and training

* **Learn**: 25 lessons in three levels (beginner -> advanced), 111 pages. Diagrams you can click to explore, "Play the idea" demonstrations, practice sets and quizzes.
* **Train**: 186 puzzles *mined and verified with Stockfish* (unique solutions), adaptive rating, 3-level hints, solution explanations. **My mistakes** turns the errors from your reviewed game into puzzles.
* **Quiz**: concept questions and questions generated from positions (best move, which tactic, free piece, material count).
* **Ask the Coach**: ask in plain English - *Why was my last move bad? What should I play? What is my opponent threatening? Is Nf3 good? What's the plan? Who is better? What is a fork? Teach me about pins. What should I work on?* Answers come from the actual position, the engine and your history.
* **Progress**: accuracy trend, puzzle rating, recurring weaknesses (from *your own* games only) and a personalised training plan with one-click links to the matching lessons and puzzles. Stored in `~/.local/share/chesscoach/progress.txt`.

When you open a PGN, the app asks which side you played; games you only analyse are never counted as your weaknesses.

## CLI examples

```sh
chesscoach analyze mygame.pgn --side white --level beginner --out annotated.pgn
chesscoach ask "what is my opponent threatening" --fen "r1bqkbnr/pppp1ppp/2n5/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR b KQkq - 3 3"
chesscoach puzzle fork
chesscoach lessons b8-forks
chesscoach progress
```

## Files

`board.hpp` rules, SAN/PGN, SEE - `uci.hpp` engine - `tactics.hpp` threats, motifs, sacrifice detection - `book.hpp` openings -
`knowledge.hpp` glossary & themes - `coach.hpp` classification & explanations - `puzzles*.hpp`, `quiz.hpp`, `lessons.hpp`,
`progress.hpp`, `ask.hpp` teaching content - `widgets.hpp`, `learn_tabs.hpp`, `gui.cpp` the Qt app - `main.cpp` the CLI -
`teach.hpp` walkthroughs and concepts - `tree.hpp` variations - `import.hpp` FEN/PGN input -
`generator.hpp` endless puzzles - `theme.hpp` look - `tools/` puzzle mining and verification - `tests/` test suite.

## Honest limits

The coach is as good as the engine depth you give it (Settings -> depth; 15+ recommended, Brilliant/Great are re-checked 4 plies deeper).
Static threat detection ignores pins on recapturing pieces, so a few "threat" notes are conservative suggestions rather than proof;
claims about lost material always come from the engine's line. Opening theory covers mainstream lines only; a move outside the book is not necessarily bad.

Game accuracy uses the Lichess formula, not Chess.com CAPS, so scores differ.

## License
GPL-3.0-only. See [LICENSE](LICENSE).
