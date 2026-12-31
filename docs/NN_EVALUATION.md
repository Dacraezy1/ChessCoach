# Neural network evaluation (2.6.0)

Labels are Stockfish depth-13 "what if" searches, not human judgements. "Shipped" means network plus safety checks.

## Depth-10 inputs, 1,165 mistakes from held-out games

Training for the retrained models: 7,404 samples (validation 635). Data from Stockfish dev-20261231-69c51ed5
(test, validation, 4,517 training) and Stockfish 16 (2,887 training). No position is in both training and test.

| Model | Accuracy | Macro-F1 |
|---|---|---|
| Old rules | 58.8% | 0.574 |
| 2.5.0 network alone | 88.2% | 0.878 |
| Retrained, 8 extra inputs, alone | 87.9% | 0.875 |
| 2.5.0 shipped | 79.3% | 0.756 |
| Retrained with a different fallback, shipped | 79.7% | 0.766 |

The retrained model was not adopted.

## Depth-15 inputs (close to the app), 847 of those mistakes, 2.5.0 weights

| Model | Accuracy | Macro-F1 |
|---|---|---|
| Old rules | 58.2% | 0.569 |
| Network alone | 81.9% | 0.815 |
| Shipped | 75.2% | 0.717 |

| Cause (shipped) | Precision | Recall | Examples |
|---|---|---|---|
| Allowed | 0.714 | 0.923 | 195 |
| Ignored threat | 0.812 | 0.835 | 310 |
| Missed chance | 0.782 | 0.747 | 182 |
| Positional | 0.608 | 0.388 | 160 |

Confusion matrix (rows: label; columns: allowed, ignored, missed, positional):

    180   5   2   8
     15 259  24  12
      4  22 136  20
     53  33  12  62

## The 60% confidence floor

Chosen on validation data. "Stated" counts mistakes where the network's cause is used.

| Data | Floor | Stated | Correct when stated | Theme correct overall |
|---|---|---|---|---|
| Validation | none | 84.4% | 87.9% | 75.4% |
| Validation | 60% | 81.7% | 88.8% | 74.8% |
| Depth 15 | none | 86.2% | 84.1% | 75.2% |
| Depth 15 | 60% | 85.0% | 84.6% | 75.0% |

With the 60% floor, the shipped result on the depth-10 test set is 78.7% (macro-F1 0.749).

Reproduce the depth-10 table: `g++ -O2 -std=c++17 -pthread -o train_coach tools/train_coach.cpp && ./train_coach eval data.txt`
(needs the data file, which is not part of the repository).

## Limits

* Inputs at depth 15 are searched deeper than the depth-13 labels, so some "errors" may be label errors.
* Games are engine self-play with random moves, not human games.
* Positions were generated from random games; near-identical (not identical) positions can occur across sets.
