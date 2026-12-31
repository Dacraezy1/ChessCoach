# ChessCoach v2.5.0

### Neural network coach
* A small C++ neural network (`nn.hpp`) now judges the main cause of a mistake: what the move allows, a threat
  that was ignored, a missed chance, or a positional error. It costs one extra Stockfish search per mistake.
* On 906 held-out mistakes, the cause as shipped (network plus safety checks) matched deeper engine "what if" tests
  79% of the time, against 60% for the old rules. The raw network scored 88% and the extra search alone 87%, but
  the checks block some of those answers so the text does not contradict the line shown. These labels are
  engine-based, not judged by human players.
* It only speaks when the board supports the claim; mates are still handled by the engine directly.
