# Changelog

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
