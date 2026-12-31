<div align="center">

<img src="packaging/chesscoach.svg" width="96" alt="ChessCoach icon">

# ChessCoach

**A chess coach that tells you why, in plain words.**

[![build](https://github.com/Dacraezy1/ChessCoach/actions/workflows/build.yml/badge.svg)](https://github.com/Dacraezy1/ChessCoach/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/Dacraezy1/ChessCoach)](https://github.com/Dacraezy1/ChessCoach/releases/latest)
[![license](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)

[Download](#-download) · [Features](#-features) · [Build from source](#-build-from-source) · [Changelog](CHANGELOG.md)

<img src="docs/screenshots/review.png" width="900" alt="Reviewing a blunder: the coach explains it next to the board">

</div>

Play or paste a game, and ChessCoach explains each mistake the way a person would:

> **That is a big mistake.** This move gives away your queen for nothing.
> They can now play knight takes the queen on e5.
>
> **Remember:** Before you capture, count what you get and what they get back.

Everything runs on your computer. No account, no API key, no cloud.

## ✨ Features

| | |
|---|---|
| **Game review** | Short answer first: what happened, what to play instead, one habit to keep. The full analysis is one click away. |
| **Play** | Play Stockfish at your level, with live coaching and hints. Your game is saved after every move. |
| **Learn** | 27 lessons from beginner to advanced, with "Your turn" positions and mastery tracking. |
| **Train** | 186 verified tactics puzzles, endless generated puzzles, and a retry list for the ones you missed. |
| **Endgame drills** | Play key endgames against Stockfish until they feel easy. |
| **Quiz & Ask the Coach** | Test yourself, or ask about threats, plans and chess terms. |
| **Progress** | Accuracy over time, recurring weaknesses and what to practise next. |

<div align="center">
<img src="docs/screenshots/learn.png" width="445" alt="An interactive lesson about forks">
<img src="docs/screenshots/drill.png" width="445" alt="A rook endgame drill">
</div>

## 📦 Download

Get the latest files from **[Releases](https://github.com/Dacraezy1/ChessCoach/releases/latest)**.

| System | File | Install |
|---|---|---|
| Windows 10 / 11 (x64) | `…-windows-x64.zip` | Unzip the folder, run `chesscoach-gui.exe` |
| Arch Linux | `….pkg.tar.zst` | `sudo pacman -U <file>` |
| Ubuntu 24.04+ | `….deb` | `sudo apt install ./<file>` |
| Fedora | `….rpm` | `sudo dnf install ./<file>` |
| Other Linux (glibc 2.39+) | `….AppImage` | `chmod +x <file>`, then run it |
| Manual install | `…-linux-x86_64.tar.gz` | Uses your system's Qt 6 (same versions as Ubuntu 24.04 or newer) |

Packages are for 64-bit x86.

### ♟ Install Stockfish

ChessCoach uses [Stockfish](https://stockfishchess.org/) for analysis and does not bundle it.

```sh
yay -S stockfish              # Arch (AUR), or stockfish-git
sudo apt install stockfish    # Ubuntu / Debian
sudo dnf install stockfish    # Fedora
```

**Windows:** [download Stockfish](https://stockfishchess.org/download/), rename it to `stockfish.exe` and put it next to
`chesscoach-gui.exe`.

It is found automatically. To use another copy, set it in **Engine → Settings**, with `$STOCKFISH`, or with `--engine`.

## 🚀 Quick start

1. Open ChessCoach and choose **New game**, or press <kbd>Ctrl</kbd>+<kbd>V</kbd> to paste a PGN or FEN.
2. Press **Review game**.
3. Click any move to read what the coach thinks. Use <kbd>[</kbd> and <kbd>]</kbd> to jump between mistakes.

| Key | Action |
|---|---|
| <kbd>←</kbd> <kbd>→</kbd> | Previous / next move |
| <kbd>Esc</kbd> | Return to the game from a side line |
| <kbd>Ctrl</kbd>+<kbd>O</kbd> / <kbd>S</kbd> | Open / save a PGN |
| <kbd>Ctrl</kbd>+<kbd>Z</kbd> | Take back a move |
| <kbd>Ctrl</kbd>+<kbd>1</kbd>…<kbd>6</kbd> | Switch tabs |
| <kbd>F</kbd> | Flip the board |

Right-drag draws arrows and right-click circles a square.

## 🏷 Move ratings

| Rating | Meaning |
|---|---|
| **Brilliant !!** | A real sacrifice that works |
| **Great !** | The one move that holds the game together |
| **Best / Excellent / Good** | Strong moves, from the top choice downwards |
| **Book** | Known opening theory |
| **Inaccuracy ?!** | There was something clearly better |
| **Mistake ? / Miss** | Real damage, or a big chance let go |
| **Blunder ??** | It can cost the game |

## 💻 Terminal version

```sh
chesscoach play                          # play in the terminal
chesscoach analyze game.pgn --side white # review a game (--all for full detail)
chesscoach ask "what is my opponent threatening" --fen "<FEN>"
chesscoach puzzle fork
chesscoach progress
```

## 🔨 Build from source

You need a C++17 compiler, `make`, `pkg-config` and Qt 6.

```sh
sudo pacman -S gcc make qt6-base pkgconf          # Arch
sudo apt install g++ make qt6-base-dev pkg-config # Ubuntu

git clone https://github.com/Dacraezy1/ChessCoach
cd ChessCoach
make
make test        # needs Stockfish; `make test-core` does not
sudo make install
```

Package it yourself with `scripts/package.sh deb|tar|rpm|arch` or `scripts/appimage.sh`.

<details>
<summary><b>Releasing a new version</b></summary>

Update the number in `version.hpp`, then push a matching tag:

```sh
git tag v2.6.0
git push origin v2.6.0
```

GitHub Actions tests, builds and publishes all packages. A release is only published when every build succeeds.

</details>

## 📄 License

[GPL-3.0](LICENSE). Stockfish is a separate project under its own GPL license.
