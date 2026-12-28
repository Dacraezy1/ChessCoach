CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pthread
PREFIX   ?= /usr/local
QT        = $(shell pkg-config --cflags --libs Qt6Widgets Qt6Network)
STOCKFISH ?= $(shell command -v stockfish 2>/dev/null || echo /usr/games/stockfish)

ifeq ($(OS),Windows_NT)
GUI_LDFLAGS = -mwindows
endif

CORE = board.hpp uci.hpp tactics.hpp teach.hpp book.hpp knowledge.hpp coach.hpp
LEARN = generator.hpp puzzles.hpp puzzles_data.hpp quiz.hpp lessons.hpp progress.hpp ask.hpp
GUI = gui.cpp widgets.hpp learn_tabs.hpp theme.hpp tree.hpp import.hpp ai.hpp

all: chesscoach-gui chesscoach

chesscoach-gui: $(GUI) $(CORE) $(LEARN)
	$(CXX) $(CXXFLAGS) -Wno-unused-parameter -fPIC -o $@ gui.cpp $(QT) $(GUI_LDFLAGS)

chesscoach: main.cpp $(CORE) $(LEARN)
	$(CXX) $(CXXFLAGS) -o $@ main.cpp

# ---- tests: rules (perft), content, parser need no engine; review tests need Stockfish
tests/bin:
	mkdir -p tests/bin

test: tests/bin
	$(CXX) $(CXXFLAGS) -o tests/bin/test_threats tests/test_threats.cpp && tests/bin/test_threats
	$(CXX) $(CXXFLAGS) -o tests/bin/test_rules tests/test_rules.cpp
	$(CXX) $(CXXFLAGS) -o tests/bin/test_content tests/test_content.cpp
	$(CXX) $(CXXFLAGS) -o tests/bin/test_ask tests/test_ask.cpp
	$(CXX) $(CXXFLAGS) -o tests/bin/test_review tests/test_review.cpp
	$(CXX) $(CXXFLAGS) -o tests/bin/test_new tests/test_new.cpp
	STOCKFISH=$(STOCKFISH) tests/bin/test_new
	tests/bin/test_rules && tests/bin/test_content && tests/bin/test_ask && STOCKFISH=$(STOCKFISH) tests/bin/test_review

install: all
	install -Dm755 chesscoach-gui $(DESTDIR)$(PREFIX)/bin/chesscoach-gui
	install -Dm755 chesscoach $(DESTDIR)$(PREFIX)/bin/chesscoach
	install -Dm644 chesscoach.desktop $(DESTDIR)$(PREFIX)/share/applications/chesscoach.desktop
	install -Dm644 packaging/chesscoach.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/chesscoach.svg
	install -Dm644 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/chesscoach/LICENSE

clean:
	rm -rf chesscoach chesscoach-gui tests/bin

.PHONY: all install clean test
