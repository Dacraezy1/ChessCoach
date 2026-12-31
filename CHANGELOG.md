# Changelog

## 2.6.0

### Clearer mistake explanations
* The short review now says **why** the move is a problem, and points out a threat that was already there and
  was left in place. Advanced players also get the line to calculate.
* Fixed: "the piece you just moved was protecting..." could be said about a piece that was not the guard.
* Fixed: a mating sacrifice could claim that only one piece was able to take it.
* Fixed: a missed tactic could overstate how much material it won.

### Neural network
* Same network and weights as 2.5.0. Retraining on new data did not give a measurable improvement.
* The network now stays silent when its probability is below 60%. On validation data this raised the share of
  its stated causes that matched deeper engine tests from 87.9% to 88.8%, and it speaks slightly less often.
  The trade-off: on the depth-10 test set the overall result went from 79.3% to 78.7% (75.2% to 75.0% at depth 15).
* At the app's own search depth, the 2.5.0 network matched depth-13 engine labels on 75% of 847 mistakes with its
  safety checks. It is weakest on positional mistakes. See `docs/NN_EVALUATION.md`.
* The training tool now splits by game, removes duplicate positions and prints precision, recall and a confusion matrix.

## 2.5.0

### Neural network coach
* A small C++ neural network (`nn.hpp`) now judges the main cause of a mistake: what the move allows, a threat
  that was ignored, a missed chance, or a positional error. It costs one extra Stockfish search per mistake.
* On 906 held-out mistakes, the cause as shipped (network plus safety checks) matched deeper engine "what if" tests
  79% of the time, against 60% for the old rules. The raw network scored 88% and the extra search alone 87%, but
  the checks block some of those answers so the text does not contradict the line shown. These labels are
  engine-based, not judged by human players.
* It only speaks when the board supports the claim; mates are still handled by the engine directly.

## 2.4.0

### Removed
* The cloud AI coach (Google Gemini): its code, tab, buttons, settings and the Qt Network dependency. A previously
  saved API key is deleted from the app's settings the next time the GUI starts.

### Coach wording
* Reviews open with a short answer in everyday language (verdict, what happened, what to play instead, one habit),
  with moves spoken as "knight to f3"; the detail is one click away. The terminal shows the short form unless `--all`.
* New **Explain this position** button; plainer sentences throughout.

### Added
* **Your turn** lesson pages: find the move on the board, with hints and a "Show answer" button.
* Two lessons: *Opening practice* (Italian, Queen's Gambit, 1...e5) and *Essential endgame technique*.
* Lesson mastery (read, practised, mastered) from quiz, practice and board scores, with review reminders.
* Endgame drills against full-strength Stockfish (New game -> Endgame drills).
* "Missed puzzles" practice and "retry the questions you missed" after a quiz.
* The game in progress is saved after every move; "Resume last game".
* Threefold repetition ends games played against the engine (GUI and terminal).
* Previous / next mistake (`[` `]`), Ctrl+Z, Ctrl+S, Ctrl+1..6, About box, `--version`.
* Arch package (PKGBUILD), portable Linux archive, checksums in releases.

### Fixed
* Windows: progress could not be saved once the file existed.
* PGN: castling written as `0-0` was silently skipped; a byte order mark or a wrapped
  `{[%clk ...]}` comment could lose tags or cut a game short.
* A program that is not a chess engine, or a frozen engine, could hang the app; a crashed engine
  is now restarted.
* A puzzle move could be accepted when the engine failed to check it.
* The window size was not remembered between runs.
* RPM claimed ownership of system directories such as `/usr/bin`.
* Building with a packager's own `CXXFLAGS` dropped `-std=c++17` and `-pthread`.

### Changed
* The progress file is backed up before each save and restored automatically if damaged.
* Windows paths with non-ASCII characters work for the engine.

## 2.3.0
* Previous release.
