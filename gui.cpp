// chesscoach-gui - Qt6 graphical chess coach powered by Stockfish.
// No Q_OBJECT anywhere on purpose: builds with plain g++ + pkg-config, no moc step.
#include <QtWidgets>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>

#include "drills.hpp"
#include "import.hpp"
#include "learn_tabs.hpp"
#include "theme.hpp"
#include "tree.hpp"
#include "version.hpp"
#include "widgets.hpp"

// ============================================================ engine worker
struct Worker : QObject {
	std::unique_ptr<Engine> eng;
	std::map<std::string, Analysis> cache;
	// how this engine was started, so that it can be restarted after a crash
	QString path;
	int threads = 1, hash = 64;
};

static bool launchEngine(Engine &e, const QString &path, int threads, int hash, std::string &err) {
	std::vector<std::string> cand;
	if (!path.isEmpty()) cand.push_back(S(path));
	if (const char *s = getenv("STOCKFISH")) cand.push_back(s);
	cand.push_back(S(QCoreApplication::applicationDirPath() + "/stockfish")); // bundled next to the app
	cand.push_back("stockfish");
	cand.push_back("/usr/bin/stockfish");
	cand.push_back("/usr/games/stockfish");
	cand.push_back("./stockfish");
	if (const char *h = getenv("HOME")) {
		cand.push_back(std::string(h) + "/Stockfish/src/stockfish");
		cand.push_back(std::string(h) + "/stockfish/src/stockfish");
	}
	for (auto &c : cand) {
		std::string le;
		if (e.start(c, le)) {
			e.option("Threads", std::to_string(threads));
			e.option("Hash", std::to_string(hash));
			e.ready();
			return true;
		}
		err = le;
	}
	return false;
}

// Runs on the worker's thread: replace an engine that has crashed or stopped answering.
static void revive(Worker *w) {
	if (!w->eng || w->eng->alive()) return;
	w->eng->stop();
	std::string err;
	try {
		if (!launchEngine(*w->eng, w->path, w->threads, w->hash, err)) w->eng.reset();
	} catch (const std::exception &) { w->eng.reset(); }
	w->cache.clear();
}

// ============================================================= main window
#include <sstream>

class MainWindow : public QMainWindow {
  public:
	enum Mode { Play, Free };

	explicit MainWindow(const QString &enginePathOverride) {
		QSettings st("chesscoach", "chesscoach");
		st.remove("aiKey"); // versions before 2.4 stored a cloud API key here
		st.remove("aiModel");
		enginePath = enginePathOverride.isEmpty() ? st.value("engine").toString() : enginePathOverride;
		depth = st.value("depth", 15).toInt();
		threads = st.value("threads", 2).toInt();
		hashMb = st.value("hash", 128).toInt();
		oppMs = st.value("oppms", 500).toInt();
		prog.load(Progress::defaultPath());
		level = (Level)std::max(0, std::min(2, prog.level));
		buildUi();
		coachW = new Worker; oppW = new Worker;
		coachW->moveToThread(&coachT);
		oppW->moveToThread(&oppT);
		coachT.start();
		oppT.start();
		startEngines();
		resize(1240, 800);
		restoreGeometry(QSettings("chesscoach", "chesscoach").value("geometry").toByteArray());
		newGame(Free, WHITE);
		showWelcome();
		if (prog.recovered) status->setText("Your progress file was damaged \u2013 the last backup was restored.");
	}
	~MainWindow() override {
		genA = -1;
		coachT.quit(); oppT.quit();
		coachT.wait(); oppT.wait();
		delete coachW; delete oppW;
	}

	// ---- scripted entry points (used by --selftest and --pgn)
	void loadPgnText(const QString &text, int asSide = -1) {
		Import im = parseImport(S(text));
		if (im.kind == Import::None) { QMessageBox::warning(this, "PGN", Q(im.error)); return; }
		loadImport(im, asSide);
	}
	void loadImport(const Import &im, int asSide) {
		tabs->setCurrentIndex(Services::PlayTab);
		if (im.kind == Import::Fen) {
			resetState(Free, WHITE, im.pos);
			tags["Event"] = "Position analysis";
			board->flipped = bar->flipped = im.pos.stm == BLACK;
			refresh();
			analyzePosition();
			return;
		}
		const Game &g = im.game;
		resetState(Free, WHITE, g.start);
		analyseAs = asSide;
		tags = g.tags;
		result = g.result;
		tree.load(g.start, g.moves);
		line = tree.mainLine();
		cursor = 0;
		board->flipped = bar->flipped = asSide == BLACK;
		sync();
		saveSession();
		refresh();
		runFullReview();
	}
	void playSanForTest(const std::string &san) { Move m; if (pos[cursor].parseSan(san, m)) applyMove(m, true); }
	std::string shownFen() const { return pos[cursor].fen(); }
	std::vector<Move> originalMoves() const { std::vector<Move> v; auto l = tree.mainLine(); for (size_t i = 1; i < l.size(); i++) v.push_back(tree.n[l[i]].m); return v; }
	bool inVariationNow() const { return !tree.n[line[cursor]].original; }
	void returnForTest() { returnToGame(); }
	void deleteForTest() { deleteVariation(); }
	void stepBackForTest() { stepBack(); }
	void stepFwdForTest() { stepFwd(); }
	void undoForTest() { undo(); }
	void importDialogForTest(const QString &text, const QString &shotPath);
	void drillForTest(int n) { startDrill(n); }
	void explainForTest() { explainPosition(); }
	void toggleDetailForTest() { onLink("more:"); }
	QString panelText() const { return panel->toPlainText(); }
	void resumeForTest() { resumeSession(); }
	bool engineReady() const { return coachOk && oppOk; }
	bool busy() const { return reviewing || engineThinking; }
	void selfPlay(const std::string &san) { Move m; if (pos.back().parseSan(san, m)) applyMove(m, true); }
	size_t moveCount() const { return moves.size(); }
	bool hasReviewAt(size_t i) const { return i < has.size() && has[i]; }
	void gotoPly(int c) { goTo(c); }
	int firstBadMove() const {
		for (size_t i = 0; i < reviews.size(); i++) if (has[i] && reviews[i].drop >= 10) return (int)i + 1;
		return (int)moves.size();
	}
	void forceNewGame(int humanColor) { newGame(Play, humanColor); }
	void doAnalyzePosition() { analyzePosition(); }
	// test hooks for the headless tour (--selftest tabs)
	QTabWidget *tabWidget() { return tabs; }
	LearnTab *learn() { return learnT; }
	TrainTab *train() { return trainT; }
	QuizTab *quiz() { return quizT; }
	AskTab *askTab() { return askT; }
	ProgressTab *progressTab() { return progT; }
	void setLevelForTest(int l) { setLevel((Level)l); }

  protected:
	void closeEvent(QCloseEvent *e) override {
		genA = -1;
		prog.save();
		saveSession();
		QSettings("chesscoach", "chesscoach").setValue("geometry", saveGeometry());
		QMainWindow::closeEvent(e);
	}
	void keyPressEvent(QKeyEvent *e) override {
		if (e->key() == Qt::Key_F) flipBoard();
		else QMainWindow::keyPressEvent(e);
	}

  private:
	// ------------------------------------------------------------- settings
	QString enginePath;
	int depth = 15, threads = 2, hashMb = 128, oppMs = 500;
	Level level = Level::Beginner;
	int analyseAs = -1; // which side the player played in a loaded game (-1: neither)
	Progress prog;
	Services sv;
	QTabWidget *tabs = nullptr;
	QComboBox *levelBox = nullptr;
	LearnTab *learnT = nullptr;
	TrainTab *trainT = nullptr;
	QuizTab *quizT = nullptr;
	AskTab *askT = nullptr;
	ProgressTab *progT = nullptr;

	// ------------------------------------------------------------- game state
	Position start;
	GameTree tree;          // the whole game including variations - the single source of truth
	bool fullDetail = false; // review panel: short plain answer (default) or everything
	std::vector<int> line;  // node ids of the line being shown (root first)
	// copies of the shown line, rebuilt by sync()
	std::vector<Move> moves;
	std::vector<Position> pos;
	std::vector<Review> reviews;
	std::vector<char> has;
	std::vector<std::optional<Score>> evalW; // white point of view, size = moves+1
	std::set<int> pending;                   // nodes waiting for a live review
	std::map<std::string, std::string> tags;
	std::string result = "*";
	int cursor = 0;
	Mode mode = Free;
	int drill = -1; // index into endgameDrills() while one is being played
	int human = WHITE;
	int gen = 0;
	std::atomic<int> genA{0};
	bool gameOver = false, engineThinking = false, reviewing = false, coachOk = false, oppOk = false;
	int hintLevel = 0;
	QString transient, lastPanel, lastMoves;
	int moveGen = 0;
	std::vector<Arrow> extraArrows;
	int hintSqv = -1;
	bool showBest = true;

	// preview of an engine line
	bool previewing = false;
	std::vector<Position> prevPos;
	std::vector<Move> prevMv;
	std::vector<std::string> prevSan;
	int prevIdx = 0, prevBase = 0; // prevBase: tree node the preview starts from

	// ------------------------------------------------------------- widgets
	BoardWidget *board;
	EvalBar *bar;
	GraphWidget *graph;
	QTextBrowser *panel;
	QTextBrowser *moveList;
	QFrame *banner;
	QLabel *bannerText, *topName, *bottomName;
	QPushButton *delVarBtn;
	QLabel *status;
	QProgressBar *progress;
	QWidget *previewBar;
	QLabel *previewLabel;
	QSpinBox *eloSpin;
	QAction *coachCheck, *arrowCheck, *termsCheck;
	QThread coachT, oppT;
	Worker *coachW = nullptr, *oppW = nullptr;

	QString tr_(const char *s) { return QString::fromUtf8(s); }

	// ------------------------------------------------------------- UI build
	QPushButton *mkBtn(const QString &t, std::function<void()> f, const QString &tip, bool primary = false) {
		auto *b = new QPushButton(t);
		b->setToolTip(tip);
		b->setFocusPolicy(Qt::TabFocus);
		b->setCursor(Qt::PointingHandCursor);
		if (primary) b->setObjectName("primary");
		connect(b, &QPushButton::clicked, this, [f] { f(); });
		return b;
	}

	void buildUi() {
		setWindowTitle("Chess Coach");
		auto *playPage = new QWidget;
		tabs = new QTabWidget;
		tabs->setDocumentMode(true);
		tabs->tabBar()->setDrawBase(false);
		setCentralWidget(tabs);
		tabs->addTab(playPage, "Play && Review");
		auto *root = new QVBoxLayout(playPage);
		root->setContentsMargins(12, 10, 12, 12);
		root->setSpacing(10);

		// ---- top bar: getting a game in, and coach settings
		auto *top = new QHBoxLayout;
		auto *newBtn = new QToolButton;
		newBtn->setText("New game \u25BE");
		newBtn->setPopupMode(QToolButton::InstantPopup);
		auto *nm = new QMenu(newBtn);
		nm->addAction("Play as White vs Stockfish", [this] { newGame(Play, WHITE); });
		nm->addAction("Play as Black vs Stockfish", [this] { newGame(Play, BLACK); });
		nm->addAction("Analysis board (move both sides)", [this] { newGame(Free, WHITE); });
		nm->addAction("Resume last game", [this] { resumeSession(); });
		auto *dm = nm->addMenu("Endgame drills");
		connect(dm, &QMenu::aboutToShow, this, [this, dm] {
			dm->clear();
			const auto &ds = endgameDrills();
			for (int i = 0; i < (int)ds.size(); i++)
				dm->addAction(QString(prog.bestScore(std::string("drill:") + ds[i].id) >= 100 ? "\u2713 " : "") + ds[i].name, [this, i] { startDrill(i); });
		});
		newBtn->setMenu(nm);
		top->addWidget(newBtn);
		top->addWidget(mkBtn("Paste FEN / PGN", [this] { importDialog(); }, "Paste a position or a whole game (Ctrl+V)"));
		top->addWidget(mkBtn("Review game", [this] { runFullReview(); }, "Analyse every move of the original game", true));
		top->addStretch(1);
		auto muted = [](const char *t) { auto *l = new QLabel(t); l->setObjectName("muted"); return l; };
		top->addWidget(muted("Elo"));
		eloSpin = new QSpinBox;
		eloSpin->setRange(800, 3000);
		eloSpin->setSingleStep(100);
		eloSpin->setValue(QSettings("chesscoach", "chesscoach").value("elo", 1400).toInt());
		top->addWidget(eloSpin);
		top->addWidget(muted("Level"));
		levelBox = new QComboBox;
		levelBox->addItems({"Beginner", "Intermediate", "Advanced"});
		levelBox->setCurrentIndex((int)level);
		levelBox->setToolTip("Adapts the explanations: plain words for beginners, concepts and numbers for intermediate, concise detail for advanced");
		top->addWidget(levelBox);
		connect(levelBox, &QComboBox::activated, this, [this](int i) { setLevel((Level)i); });
		auto *optBtn = new QToolButton;
		optBtn->setText("Options \u25BE");
		optBtn->setPopupMode(QToolButton::InstantPopup);
		auto *om = new QMenu(optBtn);
		auto toggle = [&](const QString &t) { auto *a = om->addAction(t); a->setCheckable(true); a->setChecked(true); return a; };
		coachCheck = toggle("Live coaching");
		arrowCheck = toggle("Show arrows");
		termsCheck = toggle("Explain chess terms"); termsCheck->setChecked(false);
		connect(coachCheck, &QAction::toggled, this, [this](bool on) { if (on) ensureReviewed(); refresh(); });
		connect(arrowCheck, &QAction::toggled, this, [this](bool) { refresh(); });
		connect(termsCheck, &QAction::toggled, this, [this](bool) { refresh(); });
		optBtn->setMenu(om);
		top->addWidget(optBtn);
		root->addLayout(top);

		auto *split = new QSplitter(Qt::Horizontal);
		split->setChildrenCollapsible(false);
		root->addWidget(split, 1);

		// ---- left: players, eval bar, board, navigation
		auto *leftW = new QWidget;
		auto *left = new QVBoxLayout(leftW);
		left->setContentsMargins(0, 0, 6, 0);
		topName = new QLabel;
		bottomName = new QLabel;
		topName->setObjectName("player");
		bottomName->setObjectName("player");
		left->addWidget(topName);
		auto *bb = new QHBoxLayout;
		bar = new EvalBar;
		board = new BoardWidget;
		bb->addWidget(bar);
		bb->addWidget(board, 1);
		left->addLayout(bb, 1);
		left->addWidget(bottomName);
		auto *nav = new QHBoxLayout;
		nav->addStretch(1);
		nav->addWidget(mkBtn("\u23EE", [this] { goTo(0); }, "First position (Home)"));
		nav->addWidget(mkBtn("\u25C0", [this] { stepBack(); }, "Previous move (Left arrow)"));
		nav->addWidget(mkBtn("\u25B6", [this] { stepFwd(); }, "Next move (Right arrow)"));
		nav->addWidget(mkBtn("\u23ED", [this] { goTo((int)moves.size()); }, "End of this line (End)"));
		nav->addSpacing(12);
		nav->addWidget(mkBtn("Undo", [this] { undo(); }, "Take back the last move"));
		nav->addWidget(mkBtn("Flip", [this] { flipBoard(); }, "Flip board (F)"));
		nav->addStretch(1);
		left->addLayout(nav);
		status = new QLabel;
		status->setAlignment(Qt::AlignCenter);
		status->setWordWrap(true);
		left->addWidget(status);
		progress = new QProgressBar;
		progress->setVisible(false);
		left->addWidget(progress);
		split->addWidget(leftW);

		board->canMoveColor = [this](int color) { return userMayMove(color); };
		board->onMove = [this](Move m) { applyMove(m, true); };

		// ---- right: coach, move list, graph
		auto *rightW = new QWidget;
		auto *right = new QVBoxLayout(rightW);
		right->setContentsMargins(6, 0, 0, 0);

		banner = new QFrame;
		banner->setObjectName("banner");
		auto *bl = new QHBoxLayout(banner);
		bl->setContentsMargins(10, 6, 6, 6);
		bannerText = new QLabel;
		bannerText->setWordWrap(true);
		bl->addWidget(bannerText, 1);
		delVarBtn = mkBtn("Delete variation", [this] { deleteVariation(); }, "Remove this side line. The original game is not touched.");
		bl->addWidget(delVarBtn);
		bl->addWidget(mkBtn("Return to game", [this] { returnToGame(); }, "Back to where you left the original moves (Esc)", true));
		banner->setVisible(false);
		right->addWidget(banner);

		auto *tools = new QHBoxLayout;
		tools->addWidget(mkBtn("Explain this position", [this] { explainPosition(); }, "What is going on here, in everyday words", true), 1);
		tools->addWidget(mkBtn("Hint", [this] { hint(); }, "Get a hint (click twice for the move and why)"));
		auto *more = new QToolButton;
		more->setText("More \u25BE");
		more->setPopupMode(QToolButton::InstantPopup);
		auto *mm = new QMenu(more);
		mm->addAction("Show best moves", [this] { analyzePosition(); });
		mm->addAction("Show threats", [this] { showThreats(); });
		mm->addAction("Game summary", [this] { transient = summaryHtml(); refresh(); });
		mm->addAction("Practise my mistakes", [this] { retryMistakes(); });
		mm->addAction("Previous mistake  [", [this] { gotoMistake(-1); });
		mm->addAction("Next mistake  ]", [this] { gotoMistake(+1); });
		more->setMenu(mm);
		tools->addWidget(more);
		right->addLayout(tools);

		auto *vs = new QSplitter(Qt::Vertical);
		vs->setChildrenCollapsible(false);
		panel = new QTextBrowser;
		panel->setOpenLinks(false);
		panel->setMinimumHeight(200);
		connect(panel, &QTextBrowser::anchorClicked, this, [this](const QUrl &u) { onLink(u.toString()); });
		vs->addWidget(panel);
		moveList = new QTextBrowser;
		moveList->setOpenLinks(false);
		moveList->setMinimumHeight(90);
		connect(moveList, &QTextBrowser::anchorClicked, this, [this](const QUrl &u) { onLink(u.toString()); });
		vs->addWidget(moveList);
		vs->setStretchFactor(0, 3);
		vs->setStretchFactor(1, 1);
		vs->setSizes({480, 180});
		right->addWidget(vs, 1);

		previewBar = new QWidget;
		auto *pl = new QHBoxLayout(previewBar);
		pl->setContentsMargins(0, 0, 0, 0);
		previewLabel = new QLabel;
		previewLabel->setWordWrap(true);
		previewLabel->setTextFormat(Qt::RichText);
		pl->addWidget(mkBtn("\u25C0", [this] { stepPreview(-1); }, "Previous move of the preview"));
		pl->addWidget(mkBtn("\u25B6", [this] { stepPreview(+1); }, "Next move of the preview"));
		pl->addWidget(previewLabel, 1);
		pl->addWidget(mkBtn("Explore from here", [this] { keepPreview(); }, "Keep these moves as a variation and continue playing"));
		pl->addWidget(mkBtn("Close preview", [this] { endPreview(); }, "Back to the board (Esc)"));
		previewBar->setVisible(false);
		right->addWidget(previewBar);

		graph = new GraphWidget;
		graph->onPick = [this](int i) { goTo(i); };
		right->addWidget(graph);
		split->addWidget(rightW);
		split->setStretchFactor(0, 3);
		split->setStretchFactor(1, 2);
		split->setSizes({760, 460});

		buildTabs();

		// navigation keys work anywhere on the Play page, whatever has focus
		auto key = [&](const QKeySequence &k, std::function<void()> f) {
			auto *sc = new QShortcut(k, this);
			// only while the Play page is showing, so other tabs keep their own keys
			connect(tabs, &QTabWidget::currentChanged, sc, [sc](int i) { sc->setEnabled(i == Services::PlayTab); });
			connect(sc, &QShortcut::activated, this, [f] { f(); });
		};
		key(Qt::Key_Left, [this] { stepBack(); });
		key(Qt::Key_Right, [this] { stepFwd(); });
		key(Qt::Key_Home, [this] { goTo(0); });
		key(Qt::Key_End, [this] { goTo((int)moves.size()); });
		key(Qt::Key_Escape, [this] { if (previewing) endPreview(); else returnToGame(); });
		key(QKeySequence::Paste, [this] { importDialog(QApplication::clipboard()->text()); });
		key(QKeySequence::Undo, [this] { undo(); });
		key(QKeySequence::Save, [this] { savePgn(false); });
		key(Qt::Key_BracketLeft, [this] { gotoMistake(-1); });
		key(Qt::Key_BracketRight, [this] { gotoMistake(+1); });
		for (int t = 0; t < 6; t++) {
			auto *sc = new QShortcut(QKeySequence(Qt::CTRL | (Qt::Key)(Qt::Key_1 + t)), this);
			connect(sc, &QShortcut::activated, this, [this, t] { tabs->setCurrentIndex(t); });
		}

		// menus
		setAcceptDrops(true);
		auto *full = new QShortcut(Qt::Key_F11, this);
		connect(full, &QShortcut::activated, this, [this] { setWindowState(windowState() ^ Qt::WindowFullScreen); });
		auto *fm = menuBar()->addMenu("&File");
		fm->addAction("Paste FEN / PGN\u2026", [this] { importDialog(); });
		auto *op = fm->addAction("Load PGN file\u2026", [this] { loadPgnFile(); });
		op->setShortcut(QKeySequence::Open);
		fm->addSeparator();
		fm->addAction("Copy FEN of this position", [this] { QApplication::clipboard()->setText(Q(pos[cursor].fen())); });
		fm->addAction("Copy PGN of the game", [this] { QApplication::clipboard()->setText(Q(pgnText())); });
		fm->addAction("Save PGN\u2026", [this] { savePgn(false); });
		fm->addAction("Export annotated PGN\u2026", [this] { savePgn(true); });
		fm->addSeparator();
		fm->addAction("Quit", [this] { close(); });
		auto *em = menuBar()->addMenu("&Engine");
		em->addAction("Settings\u2026", [this] { settingsDialog(); });
		auto *hm = menuBar()->addMenu("&Help");
		hm->addAction("Drawing arrows", [this] { QMessageBox::information(this, "Drawing arrows", "Right-drag: green arrow. Right-click: circle a square.\nShift: red, Ctrl: blue, Alt: yellow (arrows).\nDraw the same one again to remove it; left-click the board clears all."); });
		hm->addAction("About Chess Coach", [this] {
			QMessageBox::about(this, "About Chess Coach", QString("<h3>Chess Coach " CHESSCOACH_VERSION "</h3><p>A coach that explains your mistakes. Analysis by Stockfish.</p><p>GPL-3.0-only<br>https://github.com/Dacraezy1/ChessCoach</p>"));
		});
		hm->addAction("Keyboard shortcuts", [this] {
			QMessageBox::information(this, "Shortcuts", "Left / Right: previous / next move\nHome / End: first / last position\nEsc: return to the game (or close a preview)\nCtrl+V: paste a FEN or PGN\nCtrl+O: open a PGN file\nF11: full screen\nDrop a PGN file on the window to load it\nF: flip board\nCtrl+Z: take back  \u2022  Ctrl+S: save PGN\n[ and ]: previous / next mistake\nCtrl+1 to Ctrl+6: switch tabs\nDrag pieces, or click a piece and then a square.");
		});
	}

	void dragEnterEvent(QDragEnterEvent *e) override {
		if (e->mimeData()->hasUrls()) e->acceptProposedAction();
	}
	void dropEvent(QDropEvent *e) override {
		const auto urls = e->mimeData()->urls();
		if (urls.isEmpty()) return;
		QFile f(urls.first().toLocalFile());
		if (f.open(QIODevice::ReadOnly) && f.size() < 2000000) importDialog(QString::fromUtf8(f.readAll()));
	}

	// ------------------------------------------------------------- engines
	void startEngines() {
		coachOk = oppOk = false;
		QString path = enginePath;
		int th = threads, hs = hashMb;
		post(coachW, [this, path, th, hs] {
			coachW->eng = std::make_unique<Engine>();
			coachW->path = path; coachW->threads = th; coachW->hash = hs;
			std::string err;
			bool ok = false;
			try { ok = launchEngine(*coachW->eng, path, th, hs, err); } catch (const std::exception &e) { err = e.what(); }
			if (!ok) coachW->eng.reset();
			post(this, [this, ok, err] { coachOk = ok; engineStarted(ok, Q(err)); });
		});
		post(oppW, [this, path, hs] {
			oppW->eng = std::make_unique<Engine>();
			oppW->path = path; oppW->threads = 1; oppW->hash = std::min(hs, 64);
			std::string err;
			bool ok = false;
			try { ok = launchEngine(*oppW->eng, path, 1, std::min(hs, 64), err); } catch (const std::exception &e) { err = e.what(); }
			if (!ok) oppW->eng.reset();
			post(this, [this, ok] { oppOk = ok; });
		});
	}
	void engineStarted(bool ok, const QString &err) {
		if (!ok) {
			status->setText("<span style='color:#e0443a'>Stockfish not found \u2013 set the path in Engine \u2192 Settings</span>");
			QMessageBox::warning(this, "Stockfish not found",
			                     "Could not start Stockfish.\nBuild it from source and set its path in Engine \u2192 Settings (or export STOCKFISH=/path/to/stockfish).\n\n" + err);
			settingsDialog();
		} else updateStatus();
	}
	void settingsDialog() {
		QDialog d(this);
		d.setWindowTitle("Engine settings");
		auto *f = new QFormLayout(&d);
		auto *path = new QLineEdit(enginePath);
		path->setPlaceholderText("auto-detect (stockfish in PATH, $STOCKFISH, ~/Stockfish/src/stockfish)");
		auto *browse = new QPushButton("Browse\u2026");
		auto *row = new QHBoxLayout;
		row->addWidget(path, 1);
		row->addWidget(browse);
		connect(browse, &QPushButton::clicked, &d, [&] {
			QString p = QFileDialog::getOpenFileName(&d, "Select Stockfish binary");
			if (!p.isEmpty()) path->setText(p);
		});
		f->addRow("Stockfish binary", row);
		auto *dp = new QSpinBox; dp->setRange(8, 30); dp->setValue(depth);
		auto *th = new QSpinBox; th->setRange(1, 64); th->setValue(threads);
		auto *hs = new QSpinBox; hs->setRange(16, 8192); hs->setValue(hashMb); hs->setSuffix(" MB");
		auto *ms = new QSpinBox; ms->setRange(50, 10000); ms->setValue(oppMs); ms->setSuffix(" ms");
		f->addRow("Coach analysis depth", dp);
		f->addRow("Coach threads", th);
		f->addRow("Hash", hs);
		f->addRow("Opponent time per move", ms);
		auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
		f->addRow(bb);
		connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
		connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
		if (d.exec() != QDialog::Accepted) return;
		enginePath = path->text().trimmed();
		depth = dp->value(); threads = th->value(); hashMb = hs->value(); oppMs = ms->value();
		QSettings st("chesscoach", "chesscoach");
		st.setValue("engine", enginePath); st.setValue("depth", depth); st.setValue("threads", threads);
		st.setValue("hash", hashMb); st.setValue("oppms", oppMs);
		startEngines();
	}

	// ------------------------------------------------------------- state mgmt
	struct View {
		std::vector<Move> moves;
		std::vector<Position> pos;
		std::vector<Review> reviews;
		std::vector<char> has;
		std::vector<std::optional<Score>> evalW;
	};
	View view(const std::vector<int> &ids) const {
		View v;
		for (size_t i = 0; i < ids.size(); i++) {
			const auto &nd = tree.n[ids[i]];
			v.pos.push_back(nd.pos);
			v.evalW.push_back(nd.eval);
			if (i) { v.moves.push_back(nd.m); v.reviews.push_back(nd.review); v.has.push_back(nd.has); }
		}
		return v;
	}
	void sync() { // refresh the shown-line copies from the tree
		View v = view(line);
		moves = std::move(v.moves);
		pos = std::move(v.pos);
		reviews = std::move(v.reviews);
		has = std::move(v.has);
		evalW = std::move(v.evalW);
		cursor = std::max(0, std::min(cursor, (int)moves.size()));
	}
	void clearAids() {
		transient.clear();
		extraArrows.clear();
		hintSqv = -1;
		hintLevel = 0;
	}
	Status statusAt(int id) const { // includes threefold repetition along the way to this node
		std::vector<Position> h;
		for (int i : tree.path(id)) h.push_back(tree.n[i].pos);
		return gameStatus(h);
	}
	bool playOver() const { return statusAt(tree.mainLine().back()) != Status::Ongoing; }

	void resetState(Mode m, int humanColor, const Position &p) {
		drill = -1;
		analyseAs = -1;
		gen++;
		genA = gen;
		mode = m;
		human = humanColor;
		start = p;
		tree.reset(p);
		line = {0};
		cursor = 0;
		pending.clear();
		tags.clear();
		result = "*";
		gameOver = engineThinking = reviewing = false;
		clearAids();
		previewing = false;
		previewBar->setVisible(false);
		progress->setVisible(false);
		board->flipped = (m == Play && humanColor == BLACK);
		bar->flipped = board->flipped;
		sync();
		post(coachW, [this] {
			revive(coachW);
			if (!coachW->eng) return;
			coachW->cache.clear();
			try { coachW->eng->newGame(); } catch (const std::exception &) { revive(coachW); }
		});
	}
	void newGame(Mode m, int humanColor, int drillNo = -1) {
		Position from;
		if (drillNo >= 0) from.setFen(endgameDrills()[drillNo].fen);
		resetState(m, humanColor, from);
		drill = drillNo;
		tags["Event"] = m == Play ? "Practice game vs Stockfish" : "Analysis";
		tags["White"] = (m == Play && humanColor == WHITE) ? "You" : (m == Play ? "Stockfish" : "White");
		tags["Black"] = (m == Play && humanColor == BLACK) ? "You" : (m == Play ? "Stockfish" : "Black");
		if (m == Play) {
			int elo = eloSpin->value();
			QSettings("chesscoach", "chesscoach").setValue("elo", elo);
			bool fullStrength = drill >= 0;
			post(oppW, [this, elo, fullStrength] {
				revive(oppW);
				if (!oppW->eng) return;
				if (fullStrength) { // endgame drills are practised against best defence
					oppW->eng->option("UCI_LimitStrength", "false");
					oppW->eng->option("Skill Level", "20");
				} else if (elo >= 1320) {
					oppW->eng->option("Skill Level", "20");
					oppW->eng->option("UCI_LimitStrength", "true");
					oppW->eng->option("UCI_Elo", std::to_string(std::min(3190, elo)));
				} else {
					oppW->eng->option("UCI_LimitStrength", "false");
					oppW->eng->option("Skill Level", std::to_string(std::max(0, std::min(20, (elo - 600) / 40))));
				}
				try { oppW->eng->newGame(); } catch (const std::exception &) { revive(oppW); }
			});
		}
		refresh();
		showWelcome();
		if (m == Play && from.stm != humanColor) requestEngineMove();
	}
	void startDrill(int n) {
		const Drill &d = endgameDrills()[n];
		Position p;
		p.setFen(d.fen);
		tabs->setCurrentIndex(Services::PlayTab);
		newGame(Play, p.stm, n);
		tags["Event"] = std::string("Endgame drill: ") + d.name;
		transient = QString("<h3>Endgame drill: ") + d.name + "</h3><p><b>Goal:</b> " + d.goal + "</p><p>" + d.tip +
		            "</p><p>Stockfish defends at full strength. Use <b>Hint</b> or <b>Undo</b> whenever you like.</p>";
		refresh();
	}
	void finishDrill(Status st) {
		const Drill &d = endgameDrills()[drill];
		const Position &end = tree.n[tree.mainLine().back()].pos;
		bool won = st == Status::Checkmate && end.stm != human;
		bool ok = d.mustWin ? won : st != Status::Checkmate || won;
		if (ok) { prog.recordMastery(std::string("drill:") + d.id, 100); prog.save(); }
		QString msg = QString("<h3>") + (ok ? "\u2714 Drill complete" : "Not yet") + "</h3><p>" +
		              (ok ? QString("Well played: ") + d.name + "." : QString("The goal was: ") + d.goal + " " + d.tip) + "</p>";
		QTimer::singleShot(100, this, [this, g = gen, msg] { if (g == gen) { transient = msg; refresh(); } });
	}

	QString sessionPath() const {
		return QString::fromStdString(Progress::defaultPath()).section('/', 0, -2) + "/session.pgn";
	}
	// The game in progress is written after every move so that it survives a crash or an accidental close.
	void saveSession() {
		if (tree.mainLine().size() < 2 || drill >= 0) return;
		QSaveFile f(sessionPath());
		if (!f.open(QIODevice::WriteOnly)) return;
		std::string head = std::string("[CCMode \"") + (mode == Play ? "play" : "free") + "\"]\n[CCSide \"" + std::to_string(mySide()) + "\"]\n";
		f.write(QByteArray::fromStdString(head + pgnText()));
		f.commit();
	}
	void resumeSession() {
		QFile f(sessionPath());
		if (!f.open(QIODevice::ReadOnly)) { transient = "<p>There is no saved game to resume.</p>"; refresh(); return; }
		Game g;
		std::string err;
		if (!parsePgn(f.readAll().toStdString(), g, err) || g.moves.empty()) { transient = "<p>The saved game could not be read.</p>"; refresh(); return; }
		bool play = g.tags["CCMode"] == "play";
		int side = g.tags["CCSide"] == "1" ? BLACK : g.tags["CCSide"] == "0" ? WHITE : -1;
		tabs->setCurrentIndex(Services::PlayTab);
		resetState(play && side >= 0 ? Play : Free, side == BLACK ? BLACK : WHITE, g.start);
		tags = g.tags;
		tags.erase("CCMode"); tags.erase("CCSide"); tags.erase("SetUp"); tags.erase("FEN");
		result = g.result;
		int at = 0;
		for (auto &m : g.moves) at = tree.add(at, m);
		if (mode == Free) { analyseAs = side; tree.locked = true; }
		line = tree.mainLine();
		cursor = (int)line.size() - 1;
		sync();
		if (mode == Play) { // restore the opponent's strength without clearing the board
			int elo = eloSpin->value();
			post(oppW, [this, elo] {
				if (!oppW->eng) return;
				oppW->eng->option("UCI_LimitStrength", elo >= 1320 ? "true" : "false");
				if (elo >= 1320) { oppW->eng->option("Skill Level", "20"); oppW->eng->option("UCI_Elo", std::to_string(std::min(3190, elo))); }
				else oppW->eng->option("Skill Level", std::to_string(std::max(0, std::min(20, (elo - 600) / 40))));
			});
		}
		transient = "<p>Game restored. " + QString(mode == Play && !playOver() ? "Carry on where you left off." : "Press <b>Review game</b> to analyse it.") + "</p>";
		refresh();
		if (mode == Play && !playOver() && pos[cursor].stm != human) requestEngineMove();
	}
	// jump to the next (+1) or previous (-1) inaccuracy, mistake or blunder in the shown line
	void gotoMistake(int dir) {
		for (int c = cursor + dir; c > 0 && c <= (int)moves.size(); c += dir)
			if (has[c - 1] && isBadCls(reviews[c - 1].cls)) { goTo(c); return; }
		status->setText(dir > 0 ? "No later mistakes in this line." : "No earlier mistakes in this line.");
	}
	void showWelcome() {
		transient = mode == Play
		                ? "<h3>Game on!</h3><p>You play <b>" + QString(human == WHITE ? "White" : "Black") +
		                      "</b>. Drag a piece (or click a piece, then a square).</p><p>After every move of yours the coach tells you how good it was and <b>why</b> \u2013 "
		                      "what it hangs, what it misses, and what to play instead. Use <b>Hint</b> if you are stuck.</p>"
		                : "<h3>Analysis board</h3><p>Move pieces for both sides, or press <b>Paste FEN / PGN</b> to bring in a position or a game. "
		                  "Click any move in the list (or use \u2190 \u2192) to see what the coach thinks of it.</p>"
		                  "<p>You can try other moves at any point. They are kept as side lines and the original game stays as it was.</p>";
		if (drill < 0 && QFile::exists(sessionPath())) transient += "<p><a href='resume:0' style='color:#78b7f0'>\u25B6 Resume your last game</a></p>";
		refresh();
	}
	bool userMayMove(int) {
		if (previewing || !board) return false;
		if (mode == Play && !playOver()) return line[cursor] == tree.mainLine().back() && pos[cursor].stm == human && !engineThinking && oppOk;
		return true;
	}

	void applyMove(Move m, bool user) {
		if (previewing) return;
		if (user && mode == Play && playOver()) { // exploring a finished game must not rewrite it
			mode = Free;
			analyseAs = human;
			tree.locked = true;
		}
		auto mainIds = tree.mainLine();
		int from = user ? line[cursor] : mainIds.back();
		bool following = line[cursor] == from;
		int id = tree.add(from, m);
		clearAids();
		if (user || following) {
			line = tree.lineThrough(id);
			cursor = (int)tree.path(id).size() - 1;
		} else if (line.back() == from) line = tree.lineThrough(line[cursor]); // engine replied while we were looking back
		sync();
		const auto &nd = tree.n[id];
		const Status now = statusAt(id);
		// a repetition only ends a game being played here; on the analysis board you may carry on
		bool overNow = now != Status::Ongoing && (now != Status::Repetition || mode == Play);
		if (nd.original && overNow) {
			if (now == Status::Checkmate) result = nd.pos.stm == WHITE ? "0-1" : "1-0";
			else result = "1/2-1/2";
		}
		if (coachCheck->isChecked() && (mode == Free || user) && !nd.has) requestReview(id);
		refresh();
		if (nd.original) saveSession();
		if (overNow && nd.original) {
			if (mode == Play && drill >= 0) finishDrill(now);
			if (tree.mainLine().size() > 4) QTimer::singleShot(400, this, [this, g = gen] { if (g == gen) runFullReview(); });
		} else if (mode == Play && nd.pos.stm != human) requestEngineMove();
	}

	void requestEngineMove() {
		int tip = tree.mainLine().back();
		if (mode != Play || statusAt(tip) != Status::Ongoing || !oppOk) return;
		engineThinking = true;
		updateStatus();
		int g = gen, mg = ++moveGen;
		std::string fen = tree.n[tip].pos.fen();
		int ms = oppMs;
		post(oppW, [this, g, mg, tip, fen, ms] {
			std::string best, err;
			revive(oppW);
			try {
				if (oppW->eng) best = oppW->eng->analyse(fen, 12, ms, 1).best;
			} catch (std::exception &e) { err = e.what(); }
			post(this, [this, g, mg, tip, best, err] {
				if (g != gen || mg != moveGen || mode != Play || tree.mainLine().back() != tip) return;
				engineThinking = false;
				Move m;
				if (!findLegal(tree.n[tip].pos, best, m)) { status->setText("Engine error: " + Q(err)); return; }
				applyMove(m, false);
			});
		});
	}

	// live review of the move that leads to node `id`
	void requestReview(int id) {
		if (!coachOk || pending.count(id)) return;
		pending.insert(id);
		int g = gen, dp = depth, par = tree.n[id].parent;
		Position P = tree.n[par].pos;
		Move m = tree.n[id].m;
		bool you = P.stm == mySide();
		Level lv = level;
		ReviewCtx ctx;
		if (par > 0) {
			ctx.hasPrev = true;
			ctx.prev = tree.n[par].m;
			ctx.prevWasCapture = capturedType(tree.n[tree.n[par].parent].pos, ctx.prev) != 0;
		}
		int ply = (int)tree.path(id).size() - 2;
		post(coachW, [this, g, dp, P, m, id, par, ply, you, lv, ctx] {
			revive(coachW);
			if (!coachW->eng || genA != g) return;
			try {
				AnalyseFn an = [this](const Position &p, int d, int mpv) { return cached(p, d, mpv); };
				Review r = reviewOne(P, m, an, dp, you ? Voice::youV(lv) : Voice::side(P.stm, lv), ctx);
				r.ply = ply;
				Position A = P.after(m);
				Analysis b = cached(P, dp, 3), a = cached(A, dp, 3);
				Score bw = whitePov(b.lines.empty() ? Score{} : b.lines[0].score, P.stm);
				Score aw = whitePov(a.lines.empty() ? Score{} : a.lines[0].score, A.stm);
				post(this, [this, g, id, par, r, bw, aw] {
					if (g != gen) return;
					pending.erase(id);
					if (!tree.alive(id)) return;
					tree.n[id].review = r;
					tree.n[id].has = true;
					tree.n[par].eval = bw;
					tree.n[id].eval = aw;
					sync();
					if (cursor > 0 && (line[cursor] == id || line[cursor - 1] == id)) transient.clear();
					refresh();
				});
			} catch (std::exception &e) { post(this, [this, id, e = std::string(e.what())] { pending.erase(id); status->setText("Engine error: " + Q(e)); }); }
		});
	}
	// moves in side lines are explained when you look at them
	void ensureReviewed(bool force = false) {
		if (cursor <= 0 || previewing) return;
		int id = line[cursor];
		if (!tree.n[id].has && (force || (coachCheck->isChecked() && !tree.n[id].original))) requestReview(id);
	}
	Analysis cached(const Position &P, int dp, int mpv) { // runs on coach thread
		std::string key = P.fen() + "#" + std::to_string(dp) + "#" + std::to_string(mpv);
		auto it = coachW->cache.find(key);
		if (it != coachW->cache.end()) return it->second;
		Analysis a = evalPosition(*coachW->eng, P, dp, 0, mpv);
		if (coachW->cache.size() > 4000) coachW->cache.clear();
		coachW->cache[key] = a;
		return a;
	}

	void runFullReview() {
		const std::vector<int> ids = tree.mainLine();
		if (ids.size() < 2) { transient = "<p>Nothing to review yet \u2013 play some moves or paste a PGN.</p>"; refresh(); return; }
		if (!coachOk) { QMessageBox::warning(this, "Engine", "Stockfish is not running."); return; }
		if (reviewing) return;
		reviewing = true;
		int g = gen, dp = depth;
		Level lv = level;
		View v = view(ids);
		std::vector<Position> ps = v.pos;
		std::vector<Move> mv = v.moves;
		std::vector<char> youv;
		for (size_t i = 0; i < mv.size(); i++) youv.push_back(ps[i].stm == mySide());
		progress->setRange(0, (int)mv.size());
		progress->setValue(0);
		progress->setFormat("Reviewing game\u2026 %v/%m");
		progress->setVisible(true);
		updateStatus();
		post(coachW, [this, g, dp, lv, ps, mv, youv, ids] {
			revive(coachW);
			if (!coachW->eng) { post(this, [this] { reviewing = false; progress->setVisible(false); status->setText("Stockfish is not running."); }); return; }
			try {
				AnalyseFn an = [this](const Position &p, int d, int mpv) { return cached(p, d, mpv); };
				GameReview gr = reviewGame(
				    ps, mv, an, dp, [&](size_t i) { return youv[i] ? Voice::youV(lv) : Voice::side(ps[i].stm, lv); },
				    [&](size_t i, size_t) { post(this, [this, g, i] { if (g == gen) progress->setValue((int)i); }); }, [&] { return genA != g; });
				if (genA != g || gr.reviews.size() != mv.size()) return;
				post(this, [this, g, gr, ids] {
					if (g != gen) return;
					for (size_t i = 0; i < ids.size(); i++) {
						if (!tree.alive(ids[i])) break; // undone while reviewing
						auto &nd = tree.n[ids[i]];
						if (i < gr.evalWhite.size()) nd.eval = gr.evalWhite[i];
						if (i) { nd.review = gr.reviews[i - 1]; nd.has = true; }
					}
					reviewing = false;
					progress->setVisible(false);
					sync();
					recordGameProgress();
					if (!inVariationNow()) transient = summaryHtml();
					refresh();
				});
			} catch (std::exception &e) {
				post(this, [this, e = std::string(e.what())] { reviewing = false; progress->setVisible(false); status->setText("Engine error: " + Q(e)); });
			}
		});
	}

	// ------------------------------------------------------------- teaching helpers
	void buildTabs() {
		sv.analyse = [this](const Position &P, int mpv, std::function<void(Analysis)> cb) {
			int dp = depth;
			post(coachW, [this, P, mpv, dp, cb] {
				revive(coachW);
				Analysis a;
				if (!coachW->eng) { post(this, [cb, a] { cb(a); }); return; }
				try { a = cached(P, dp, mpv); } catch (std::exception &) {}
				post(this, [cb, a] { cb(a); });
			});
		};
		sv.currentPosition = [this] { return pos[std::min<size_t>(cursor, pos.size() - 1)]; };
		sv.selectedReview = [this]() -> const Review * { return cursor > 0 && cursor <= (int)has.size() && has[cursor - 1] ? &reviews[cursor - 1] : nullptr; };
		sv.launchEngine = [this] { return PuzzleFactory::Launch([path = enginePath](Engine &e, std::string &err) { return launchEngine(e, path, 1, 32, err); }); };
		sv.level = [this] { return level; };
		sv.switchTab = [this](int i) { tabs->setCurrentIndex(i); };
		sv.mistakePuzzles = [this] { return mistakePuzzlesFromReviews(); };
		sv.showArrows = [this](const std::vector<std::string> &mv) {
			extraArrows.clear();
			const Position &P = pos[std::min<size_t>(cursor, pos.size() - 1)];
			for (auto &u : mv) { Move m; if (findLegal(P, u, m)) extraArrows.push_back({m.from, m.to, QColor("#2f9e44")}); }
			refresh();
		};
		sv.engineOk = [this] { return coachOk; };
		sv.progress = &prog;
		sv.save = [this] { prog.save(); };
		learnT = new LearnTab(sv);
		trainT = new TrainTab(sv);
		quizT = new QuizTab(sv);
		askT = new AskTab(sv);
		progT = new ProgressTab(sv);
		tabs->addTab(learnT, "Learn");
		tabs->addTab(trainT, "Train");
		tabs->addTab(quizT, "Quiz");
		tabs->addTab(askT, "Ask the Coach");
		tabs->addTab(progT, "Progress");
		learnT->startPuzzles = [this](const std::string &t, int n, LearnTab::Graded done) { trainT->startTheme(t, n, done); tabs->setCurrentIndex(Services::TrainT); };
		learnT->startQuiz = [this](const std::string &k, int n, LearnTab::Graded done) { quizT->begin(k, n, done); tabs->setCurrentIndex(Services::QuizT); };
		auto openLesson = [this](const std::string &id) { if (id.empty()) { tabs->setCurrentIndex(Services::LearnT); return; } learnT->openLesson(id); tabs->setCurrentIndex(Services::LearnT); };
		auto openPuzzles = [this](const std::string &t) { trainT->startTheme(t, 5); tabs->setCurrentIndex(Services::TrainT); };
		askT->openLesson = openLesson;
		askT->openPuzzles = openPuzzles;
		progT->openLesson = openLesson;
		progT->openPuzzles = openPuzzles;
		connect(tabs, &QTabWidget::currentChanged, this, [this](int i) { if (i == Services::ProgressT) progT->refresh(); if (i == Services::LearnT) learnT->rebuildList(); });
	}
	int mySide() const { return mode == Play ? human : analyseAs; }
	void setLevel(Level l) {
		level = l;
		prog.level = (int)l;
		prog.save();
		QSettings("chesscoach", "chesscoach").setValue("level", (int)l);
		bool any = false;
		for (int id : tree.mainLine()) any |= tree.n[id].has;
		for (auto &nd : tree.n) if (!nd.original) nd.has = false; // variations are re-explained when visited
		sync();
		if (any && coachOk && !reviewing) runFullReview(); // analyses are cached, so re-explaining is quick
		else refresh();
		ensureReviewed();
	}
	void recordGameProgress() {
		const View M = view(tree.mainLine());
		const auto &moves = M.moves; const auto &reviews = M.reviews; const auto &has = M.has;
		for (auto c : has) if (!c) return;
		if (moves.size() < 4) return;
		std::string w = tags.count("White") ? tags["White"] : "White", b = tags.count("Black") ? tags["Black"] : "Black";
		GameRecord g = makeGameRecord(reviews, w, b, result, mySide());
		if (mySide() >= 0 && mode == Play) { (human == WHITE ? w : b) = "You"; g.white = w; g.black = b; }
		prog.recordGame(g);
		prog.save();
		if (progT) progT->refresh();
	}
	std::vector<Puzzle> mistakePuzzlesFromReviews() {
		const View M = view(tree.mainLine());
		const auto &reviews = M.reviews; const auto &has = M.has;
		std::vector<std::pair<double, int>> v;
		for (size_t i = 0; i < reviews.size() && i < has.size(); i++) {
			if (!has[i] || !isBadCls(reviews[i].cls) || reviews[i].best.null() || reviews[i].drop < 8) continue;
			if (mySide() >= 0 && reviews[i].mover != mySide()) continue;
			v.push_back({reviews[i].drop, (int)i});
		}
		std::sort(v.rbegin(), v.rend());
		std::vector<Puzzle> out;
		for (size_t k = 0; k < v.size() && k < 8; k++) out.push_back(puzzleFromReview(reviews[v[k].second], v[k].second));
		return out;
	}
	void retryMistakes() {
		auto pz = mistakePuzzlesFromReviews();
		if (pz.empty()) { transient = "<p>No mistakes to retry yet. Press <b>Review game</b> first - the coach turns your mistakes into puzzles.</p>"; refresh(); return; }
		trainT->startMistakes();
		tabs->setCurrentIndex(Services::TrainT);
	}
	void showThreats() {
		if (previewing) endPreview();
		const Position &P = pos[std::min<size_t>(cursor, pos.size() - 1)];
		transient = Q(threatsHtml(P)) + "<p style='color:#888'>Red arrows show the opponent's threatening moves.</p>";
		extraArrows.clear();
		for (auto &t : threatsAgainst(P, P.stm, 3)) extraArrows.push_back({t.m.from, t.m.to, QColor("#c0392b")});
		if (arrowCheck && !arrowCheck->isChecked()) arrowCheck->setChecked(true);
		refresh();
	}

	// ------------------------------------------------------------- hint / analyze position
	// A tour of the position in everyday words, built from the rules engine and the coach's own analysis.
	void explainPosition() {
		if (previewing) endPreview();
		const Position &P = pos[std::min<size_t>(cursor, pos.size() - 1)];
		const Status st = statusAt(line[cursor]);
		QString h = "<h3>What is going on here?</h3>";
		if (st != Status::Ongoing) {
			h += st == Status::Checkmate ? QString("<p>It is checkmate. The game is over.</p>") : "<p>This is a draw (" + QString(drawReason(st)) + ").</p>";
			transient = h;
			refresh();
			return;
		}
		const int me = mode == Play ? human : P.stm;
		const bool you = mode == Play;
		const QString who = you ? QString("You") : Q(colorName(me));
		h += "<p><b>" + Q(colorName(P.stm)) + " to move.</b> ";
		if (cursor < (int)evalW.size() && evalW[cursor]) {
			const Score &w = *evalW[cursor];
			const double wp = me == WHITE ? winPct(w) : 100 - winPct(w);
			h += who + (you ? " are " : " is ") + Q(chanceWords(wp)) + ".";
		}
		const int md = matDiff(P, me);
		if (md == 0) h += " Both sides have the same material.";
		else if (md > 0) h += " " + who + (you ? " have " : " has ") + Q(matWords(md)) + " more.";
		else h += " " + who + (you ? " are " : " is ") + Q(matWords(-md)) + " behind.";
		h += "</p>";
		if (P.inCheck()) h += "<p><b>The king is in check.</b> It has to move, something has to block, or the attacker has to be captured.</p>";
		else {
			auto th = threatsAgainst(P, P.stm, 3);
			h += "<p><b>What the other side wants:</b></p>";
			if (th.empty()) h += "<p>No immediate threat. There is time to improve a piece.</p>";
			else {
				h += "<ul>";
				for (auto &t : th) h += "<li>It " + E(t.text) + ".</li>";
				h += "</ul>";
			}
			QStringList loose;
			for (int s : loosePieces(P, P.stm)) loose << E(pieceOn(P, s));
			if (!loose.isEmpty()) h += "<p><b>Look after:</b> the " + loose.join(" and the ") + " can be taken.</p>";
		}
		h += "<p><b>Before you move, ask yourself:</b></p><ol><li>Is anything of mine under attack?</li><li>Do I have a check or a capture that wins something?</li><li>If I play my move, what can they do next?</li></ol>";
		h += "<p style='color:#888'>Want a concrete move? Press <b>Hint</b>.</p>";
		transient = h;
		refresh();
	}
	void hint() {
		if (previewing) endPreview();
		if (mode == Play && (gameOver || pos.back().stm != human || cursor != (int)moves.size())) { transient = "<p>Hints are available on your turn.</p>"; refresh(); return; }
		if (cursor >= (int)pos.size()) return;
		Position P = pos[cursor];
		if (P.legal().empty()) return;
		int g = gen, dp = depth, cur = cursor, lvl = hintLevel;
		transient = "<p><i>Thinking\u2026</i></p>";
		refresh();
		post(coachW, [this, g, dp, P, cur, lvl] {
			revive(coachW);
			if (!coachW->eng) return;
			try {
				Analysis a = cached(P, dp, 1);
				post(this, [this, g, P, cur, lvl, a] {
					if (g != gen || cur != cursor) return;
					Move b;
					if (a.lines.empty() || a.lines[0].pv.empty() || !findLegal(P, a.lines[0].pv[0], b)) { transient = "<p>No hint available.</p>"; refresh(); return; }
					if (lvl == 0) {
						hintSqv = b.from;
						transient = "<h3>\U0001F4A1 Hint</h3><p>Look at your <b>" + Q(pieceName(typeOf(P.b[b.from]))) + "</b> (highlighted). What can it do? Press <b>Hint</b> again to see the move.</p>";
						hintLevel = 1;
					} else {
						hintSqv = -1;
						extraArrows = {{b.from, b.to, QColor("#2f9e44")}};
						auto d = describeMove(P, b);
						QString h = "<h3>\U0001F4A1 Best move: <span style='color:#6cbf3c'>" + Q(P.san(b)).toHtmlEscaped() + "</span> (" + Q(fmtEval(whitePov(a.lines[0].score, P.stm))) + ")</h3>";
						if (!d.empty()) h += "<p>Why: it " + Q(joinAnd(d)).toHtmlEscaped() + ".</p>";
						h += "<p>Engine line: " + Q(pvLine(P, a.lines[0].pv, 7)).toHtmlEscaped() + "</p>";
						transient = h;
						hintLevel = 2;
					}
					refresh();
				});
			} catch (std::exception &e) { post(this, [this, e = std::string(e.what())] { status->setText("Engine error: " + Q(e)); }); }
		});
	}

	void analyzePosition() {
		if (previewing) endPreview();
		if (cursor >= (int)pos.size() || !coachOk) return;
		Position P = pos[cursor];
		int g = gen, dp = depth, cur = cursor;
		transient = "<p><i>Analysing position\u2026</i></p>";
		refresh();
		post(coachW, [this, g, dp, P, cur] {
			if (!coachW->eng) return;
			try {
				Analysis a = cached(P, dp, 3);
				post(this, [this, g, P, cur, a] {
					if (g != gen || cur != cursor) return;
					if (a.lines.empty() || a.lines[0].pv.empty()) { transient = "<h3>Game over</h3><p>No legal moves in this position.</p>"; refresh(); return; }
					Score s = a.lines[0].score;
					QString h = "<h3>Position analysis</h3><p><b>" + Q(fmtEval(whitePov(s, P.stm))) + "</b> \u2013 " +
					            Q(evalWords(winPct(s), colorName(P.stm), colorName(1 - P.stm))) + ". " + Q(colorName(P.stm)) + " to move.</p>";
					for (int c = 0; c < 2; c++) {
						auto lp = loosePieces(P, c);
						if (lp.empty()) continue;
						std::vector<std::string> n;
						for (int q : lp) n.push_back(pieceOn(P, q));
						h += "<p style='color:#e6b800'>\u26A0 " + Q(colorName(c)) + "'s pieces under pressure: " + Q(joinAnd(n)).toHtmlEscaped() + "</p>";
					}
					extraArrows.clear();
					static const char *cols[] = {"#2f9e44", "#2d6cdf", "#9a9a9a"};
					h += "<p><b>Best moves</b></p><ol>";
					for (size_t i = 0; i < a.lines.size(); i++) {
						Move m;
						if (a.lines[i].pv.empty() || !findLegal(P, a.lines[i].pv[0], m)) continue;
						extraArrows.push_back({m.from, m.to, QColor(cols[std::min<size_t>(i, 2)])});
						auto d = describeMove(P, m);
						h += "<li><b>" + Q(P.san(m)).toHtmlEscaped() + "</b> <span style='color:#aaa'>" + Q(fmtEval(whitePov(a.lines[i].score, P.stm))) + "</span> \u2013 " +
						     Q(pvLine(P, a.lines[i].pv, 6)).toHtmlEscaped();
						if (!d.empty()) h += "<br><i>idea: it " + Q(joinAnd(d)).toHtmlEscaped() + "</i>";
						h += "</li>";
					}
					h += "</ol>";
					transient = h;
					refresh();
				});
			} catch (std::exception &e) { post(this, [this, e = std::string(e.what())] { status->setText("Engine error: " + Q(e)); }); }
		});
	}

	void undo() {
		if (previewing) endPreview();
		if (moves.empty()) return;
		int tip = line.back();
		if (tree.n[tip].original && tree.locked) {
			transient = "<p>The original game is protected. Undo only removes moves you tried in side lines.</p>";
			refresh();
			return;
		}
		int victim = tip;
		if (mode == Play && tree.n[tip].original) // take back up to and including your own last move
			while (tree.n[victim].parent > 0 && tree.n[tree.n[victim].parent].pos.stm != human) victim = tree.n[victim].parent;
		int back = tree.n[victim].parent;
		bool wasOriginal = tree.n[victim].original;
		tree.erase(victim);
		if (wasOriginal) QTimer::singleShot(0, this, [this] { saveSession(); });
		moveGen++;
		engineThinking = false;
		if (wasOriginal) result = "*";
		line = tree.lineThrough(back);
		cursor = (int)tree.path(back).size() - 1;
		clearAids();
		sync();
		refresh();
		if (mode == Play && !playOver() && tree.n[tree.mainLine().back()].pos.stm != human) requestEngineMove();
	}

	// ------------------------------------------------------------- navigation
	void goNode(int id) {
		if (previewing) endPreview();
		int c = (int)tree.path(id).size() - 1;
		if (c != cursor || line[cursor] != id) clearAids();
		line = tree.lineThrough(id);
		cursor = c;
		sync();
		ensureReviewed();
		refresh();
	}
	void goTo(int c) {
		c = std::max(0, std::min((int)moves.size(), c));
		goNode(line[c]); // on an original move, "forward" follows the original game again
	}
	void stepBack() { if (previewing) stepPreview(-1); else goTo(cursor - 1); }
	void stepFwd() { if (previewing) stepPreview(+1); else goTo(cursor + 1); }
	void returnToGame() {
		int id = line[cursor];
		if (!tree.n[id].original) goNode(tree.branchPoint(id));
	}
	void deleteVariation() {
		int id = line[cursor];
		if (tree.n[id].original) return;
		while (!tree.n[tree.n[id].parent].original) id = tree.n[id].parent;
		int back = tree.n[id].parent;
		tree.erase(id);
		line = tree.lineThrough(back);
		cursor = (int)tree.path(back).size() - 1;
		clearAids();
		sync();
		refresh();
	}
	void flipBoard() { board->flipped = !board->flipped; bar->flipped = board->flipped; bar->update(); refresh(); }

	// ------------------------------------------------------------- previews
	void startPreview(int ply, const Position &from, const std::vector<Move> &seq) {
		previewing = true;
		prevBase = line[std::max(0, std::min(ply, (int)line.size() - 1))];
		prevPos.assign(1, from);
		prevMv = seq;
		prevSan.clear();
		Position p = from;
		for (auto &m : seq) { prevSan.push_back(p.san(m)); p = p.after(m); prevPos.push_back(p); }
		prevIdx = 0;
		previewBar->setVisible(true);
		refresh();
	}
	void stepPreview(int d) {
		prevIdx = std::max(0, std::min((int)prevMv.size(), prevIdx + d));
		refresh();
	}
	void endPreview() { previewing = false; previewBar->setVisible(false); refresh(); }
	void keepPreview() {
		if (mode == Play && !playOver()) { transient = "<p>Finish or abandon the game before exploring other lines.</p>"; endPreview(); return; }
		if (mode == Play) { mode = Free; analyseAs = human; tree.locked = true; }
		int id = prevBase;
		for (int i = 0; i < prevIdx; i++) id = tree.add(id, prevMv[i]);
		previewing = false;
		previewBar->setVisible(false);
		goNode(id);
	}
	std::vector<Move> pvMoves(const Position &p, const std::vector<std::string> &pv) {
		std::vector<Move> out;
		playPv(p, pv, 40, &out);
		return out;
	}
	void onLink(const QString &l) {
		if (l.startsWith("resume:")) { resumeSession(); return; }
		if (l.startsWith("ply:")) { auto m = tree.mainLine(); int i = l.mid(4).toInt() + 1; if (i >= 0 && i < (int)m.size()) goNode(m[i]); return; }
		if (l.startsWith("node:")) { int id = l.mid(5).toInt(); if (tree.alive(id)) goNode(id); return; }
		if (l == "more:") { fullDetail = !fullDetail; refresh(); return; }
		if (l == "analyse:") { ensureReviewed(true); refresh(); return; }
		if (l.startsWith("retry:")) { retryMistakes(); return; }
		if (l.startsWith("ask:")) { tabs->setCurrentIndex(Services::AskT); return; }
		if (l.startsWith("lesson:")) { learnT->openLesson(S(l.mid(7))); tabs->setCurrentIndex(Services::LearnT); return; }
		if (l.startsWith("puzzles:")) { trainT->startTheme(S(l.mid(8)), 5); tabs->setCurrentIndex(Services::TrainT); return; }
		if (l.startsWith("palt:")) {
			auto parts = l.mid(5).split(':');
			if (parts.size() == 2) {
				int ply = parts[0].toInt(), k = parts[1].toInt();
				if (ply >= 0 && ply < (int)moves.size() && has[ply] && k >= 0 && k < (int)reviews[ply].alts.size()) startPreview(ply, pos[ply], pvMoves(pos[ply], reviews[ply].alts[k].pv));
			}
			return;
		}
		int c = l.indexOf(':');
		if (c < 0) return;
		QString kind = l.left(c);
		int ply = l.mid(c + 1).toInt();
		if (ply < 0 || ply >= (int)moves.size() || !has[ply]) return;
		const Review &r = reviews[ply];
		const Position &P = pos[ply];
		if (kind == "best") { showBest = !showBest; refresh(); }
		else if (kind == "pbest") startPreview(ply, P, pvMoves(P, r.bestPv));
		else if (kind == "pplayed") {
			std::vector<Move> seq{r.m};
			for (auto &m : pvMoves(P.after(r.m), r.afterPv)) seq.push_back(m);
			startPreview(ply, P, seq);
		}
	}

	// ------------------------------------------------------------- rendering
	QString evalStr(const std::optional<Score> &s) { return s ? Q(fmtEval(*s)) : "?"; }

	void updateStatus() {
		QString s;
		Status st = statusAt(line[cursor]);
		if (!coachOk && !oppOk) s = "Starting Stockfish\u2026";
		else if (st != Status::Ongoing)
			s = st == Status::Checkmate ? "<b>Checkmate</b> \u2013 " + QString(pos[cursor].stm == WHITE ? "Black" : "White") + " wins"
			                            : "<b>Draw</b> (" + QString(drawReason(st)) + ")";
		else if (reviewing) s = "Coach is reviewing the whole game\u2026";
		else if (mode == Play && !playOver()) s = engineThinking ? "Stockfish is thinking\u2026" : (tree.n[tree.mainLine().back()].pos.stm == human ? "<b>Your move</b>" : "Waiting for Stockfish\u2026");
		else s = QString::fromStdString(colorName(pos[cursor].stm)) + " to move";
		if (cursor < (int)moves.size()) s += "  <span style='color:#8e9ba8'>(move " + QString::number(cursor) + " of " + QString::number(moves.size()) + " in this line)</span>";
		status->setText(s);
	}

	void updatePlayers(const Position &shown) {
		auto text = [&](int c) {
			const char *k = c == WHITE ? "White" : "Black";
			QString n = tags.count(k) && tags.at(k) != "?" ? Q(tags.at(k)).toHtmlEscaped() : QString(k);
			QString h = QString(c == WHITE ? "\u25CB " : "\u25CF ") + n;
			int d = matDiff(shown, c);
			if (d > 0) h += "  <span style='color:#8e9ba8'>+" + QString::number(d) + "</span>";
			return h;
		};
		int bottom = board->flipped ? BLACK : WHITE;
		bottomName->setText(text(bottom));
		topName->setText(text(1 - bottom));
	}

	void refresh() {
		updateStatus();
		Position shown;
		Move lastMv;
		if (previewing) {
			shown = prevPos[prevIdx];
			if (prevIdx > 0) lastMv = prevMv[prevIdx - 1];
		} else {
			shown = pos[cursor];
			if (cursor > 0) lastMv = moves[cursor - 1];
		}
		board->setPosition(shown);
		board->last = lastMv;
		board->arrows.clear();
		board->badgeSq = -1;
		board->hintSq = previewing ? -1 : hintSqv;
		updatePlayers(shown);
		if (!previewing) {
			bool arrows = arrowCheck->isChecked();
			if (cursor > 0 && has[cursor - 1]) {
				const Review &r = reviews[cursor - 1];
				if (arrows && showBest && !r.isBest && r.drop >= 5 && !r.best.null()) {
					board->arrows.push_back({r.m.from, r.m.to, QColor(mode == Free ? "#ef8a17" : "#c0392b")}); // red is kept for threats on the analysis board
					board->arrows.push_back({r.best.from, r.best.to, QColor("#2f9e44")});
				}
				QString bt = clsBadge(r.cls);
				if (!bt.isEmpty()) { board->badgeSq = r.m.to; board->badgeText = bt; board->badgeCol = clsCol(r.cls); }
			}
			if (arrows) for (auto &a : extraArrows) board->arrows.push_back(a);
		}
		if (mode == Free) // analysis board: threats are always shown, without waiting for the engine
			for (auto &a : threatArrows(shown)) board->arrows.push_back({a.first, a.second, QColor("#e02424")});
		board->update();
		// eval bar
		std::optional<Score> ev;
		for (int i = std::min<int>(cursor, (int)evalW.size() - 1); i >= 0 && !ev; i--) ev = evalW[i];
		bar->wp = ev ? winPct(*ev) : 50;
		bar->text = ev ? Q(fmtEval(*ev)) : "";
		bar->update();
		// variation banner
		int id = line[cursor];
		bool side = !tree.n[id].original;
		banner->setVisible(side);
		if (side) {
			auto p = tree.path(tree.branchPoint(id));
			QString at = "the start position";
			if (p.size() > 1) {
				const Position &b = tree.n[tree.n[p.back()].parent].pos;
				at = QString::number(b.full) + (b.stm == WHITE ? ". " : "\u2026 ") + Q(b.san(tree.n[p.back()].m)).toHtmlEscaped();
			}
			bannerText->setText("<b>Side line</b> after " + at + ". The original game is unchanged.");
		}
		// panel: keep the scroll position when the same content is redrawn
		QString body = wrap(!transient.isEmpty() ? transient : htmlForPly(cursor - 1));
		if (body != lastPanel) { lastPanel = body; panel->setHtml(body); }
		// preview label
		if (previewing) {
			QString t;
			Position p = prevPos[0];
			for (size_t i = 0; i < prevMv.size(); i++) {
				QString num = p.stm == WHITE ? QString::number(p.full) + ". " : (i == 0 ? QString::number(p.full) + "\u2026 " : "");
				QString mv = Q(prevSan[i]).toHtmlEscaped();
				if ((int)i + 1 == prevIdx) mv = "<b style='color:#e0ac4f'>" + mv + "</b>";
				t += num + mv + " ";
				p = p.after(prevMv[i]);
			}
			previewLabel->setText("<span style='color:#8e9ba8'>Preview:</span> " + t);
		}
		rebuildMoveList();
		// graph
		graph->wp.clear();
		graph->marks.assign(moves.size() + 1, QColor(0, 0, 0, 0));
		for (size_t i = 0; i < evalW.size(); i++) graph->wp.push_back(evalW[i] ? std::optional<double>(winPct(*evalW[i])) : std::nullopt);
		for (size_t i = 0; i < moves.size(); i++)
			if (has[i] && (reviews[i].drop >= 5 || reviews[i].cls == "Brilliant" || reviews[i].cls == "Great")) graph->marks[i + 1] = clsCol(reviews[i].cls);
		graph->cursor = cursor;
		graph->update();
	}

	// ---- move list: the original game in two columns, side lines indented underneath
	QString moveLink(int id) {
		const auto &nd = tree.n[id];
		const Position &b = tree.n[nd.parent].pos;
		QString t = Q(b.san(nd.m)).toHtmlEscaped(), col = nd.original ? "#e7ebef" : "#aab6c2";
		if (nd.has) {
			const std::string &c = nd.review.cls;
			t += Q(clsSymbol(c));
			if (isBadCls(c) || c == "Brilliant" || c == "Great") col = clsCol(c).name();
		}
		QString style = "text-decoration:none; color:" + col;
		if (id == line[cursor]) style = "text-decoration:none; color:#1b1408; background-color:#e0ac4f";
		return "<a name='n" + QString::number(id) + "' href='node:" + QString::number(id) + "' style='" + style + "'>&nbsp;" + t + "&nbsp;</a>";
	}
	QString moveNumber(int id, bool force) {
		const Position &b = tree.n[tree.n[id].parent].pos;
		if (b.stm == WHITE) return QString::number(b.full) + ". ";
		return force ? QString::number(b.full) + "\u2026 " : QString();
	}
	QString variation(int id) { // a side line with its own nested alternatives
		QString h = moveNumber(id, true) + moveLink(id) + " ";
		bool force = false;
		for (int at = id; !tree.n[at].kids.empty();) {
			const auto &k = tree.n[at].kids;
			h += moveNumber(k[0], force) + moveLink(k[0]) + " ";
			force = false;
			for (size_t i = 1; i < k.size(); i++) { h += "(" + variation(k[i]) + ") "; force = true; }
			at = k[0];
		}
		return h;
	}
	void rebuildMoveList() {
		const auto main = tree.mainLine();
		QString h = "<table width='100%' cellspacing='0' cellpadding='3'>";
		bool open = false; // a table row with only the white cell written
		auto sideLines = [&](int node) {
			QString block;
			for (int k : tree.n[node].kids)
				if (!tree.n[k].original) block += "<tr><td></td><td colspan='2' bgcolor='#232b34' style='color:#aab6c2'>\u21B3 " + variation(k) + "</td></tr>";
			return block;
		};
		for (size_t i = 1; i < main.size(); i++) {
			const Position &b = tree.n[main[i - 1]].pos;
			QString num = "<tr><td width='40' style='color:#8e9ba8'>" + QString::number(b.full) + ".</td>";
			QString blank = "<td width='45%' style='color:#8e9ba8'>\u2026</td>";
			QString alts = sideLines(main[i - 1]); // alternatives to move i go under it
			if (b.stm == WHITE) {
				h += num + "<td width='45%'>" + moveLink(main[i]) + "</td>";
				open = true;
				if (!alts.isEmpty()) { h += "<td></td></tr>" + alts; open = false; }
			} else {
				if (!open) h += num + blank;
				h += "<td>" + moveLink(main[i]) + "</td></tr>" + alts;
				open = false;
			}
		}
		if (open) h += "<td></td></tr>";
		h += sideLines(main.back()) + "</table>";
		if (main.size() < 2 && tree.n[0].kids.empty()) h = "<p style='color:#8e9ba8'>Moves will appear here.</p>";
		if (h != lastMoves) { lastMoves = h; moveList->setHtml(h); }
		if (cursor > 0) moveList->scrollToAnchor("n" + QString::number(line[cursor]));
		else moveList->verticalScrollBar()->setValue(0);
	}

	QString wrap(const QString &body) {
		return "<html><body style='font-size:14px;'>" + body + "</body></html>";
	}

	QString htmlForPly(int ply) {
		if (ply < 0) return mode == Play ? "<p>Make your move.</p>" : "<p>Start position. Move a piece, or load a PGN.</p>";
		const Position &P = pos[ply];
		const Move &m = moves[ply];
		std::string label = std::to_string(P.full) + (P.stm == WHITE ? ". " : "... ") + P.san(m);
		if (has[ply]) return reviewHtml(reviews[ply], ply);
		QString h = "<h3>" + Q(label).toHtmlEscaped() + "</h3>";
		if (mode == Play && P.stm != human) {
			if (ply > 0 && has[ply - 1] && pos[ply - 1].stm == human) h = "<p style='color:#888'>Feedback on your last move:</p>" + reviewHtml(reviews[ply - 1], ply - 1) + "<hr>" + h;
			h += "<p>Stockfish played <b>" + Q(P.san(m)).toHtmlEscaped() + "</b>.</p>";
			const Position &A = pos[ply + 1];
			std::vector<std::string> warn;
			if (A.inCheck()) warn.push_back("your king is in check");
			for (auto &t : threatsAgainst(A, human, 2)) warn.push_back("the opponent " + t.text);
			if (!warn.empty()) h += "<p style='color:#e6b800'>\u26A0 Watch out: " + Q(joinAnd(warn)).toHtmlEscaped() + ".</p>";
			auto lo = loosePieces(A, 1 - human);
			for (int s : lo) { h += "<p style='color:#6cbf3c'>\U0001F3AF Opportunity: the opponent's " + Q(pieceOn(A, s)).toHtmlEscaped() + " is loose.</p>"; break; }
			h += "<p style='color:#888'>Press <b>Hint</b> if you want help finding a move.</p>";
		} else if (pending.count(line[ply + 1])) h += "<p><i>Coach is analysing this move\u2026</i></p>";
		else h += "<p>Not analysed yet. <a href='analyse:'>Explain this move</a>, or press <b>Review game</b> to analyse the whole game.</p>";
		return h;
	}

	QString reviewHtml(const Review &r, int ply) {
		QString col = clsCol(r.cls).name();
		bool bad = isBadCls(r.cls);
		bool special = r.cls == "Brilliant" || r.cls == "Great";
		QString P_ = QString::number(ply);
		QString h = "<div style='font-size:19px'><b>" + E(moveLabel(r)) + Q(clsSymbol(r.cls)) + "</b> &nbsp;<span style='color:" + col + "'><b>" + Q(r.cls) + "</b></span>";
		if (r.confirmed) h += " <span style='font-size:11px; color:#8aa'>(verified at greater depth)</span>";
		h += "</div>";
		h += "<p style='font-size:17px; margin-top:6px'><b>" + E(r.headline) + "</b></p>";
		h += "<p style='font-size:15px'>" + E(r.happened) + "</p>";
		if (!r.reason.empty()) h += "<p><b>Why:</b> " + E(r.reason) + "</p>";
		if (!r.threat.empty()) h += "<p><b>Watch out:</b> " + E(r.threat) + "</p>";
		if (!r.instead.empty()) h += cssBox("#1f3129", "<b style='color:#8cc152'>Play this instead</b><br>" + E(r.instead));
		if (!r.remember.empty()) h += cssBox("#2b2540", "<b style='color:#b79cf0'>Remember</b><br>" + E(r.remember));
		if (bad && !r.best.null()) {
			h += "<p><a href='pbest:" + P_ + "' style='color:#78b7f0'>\u25B6 Show me the better move</a>";
			if (!r.afterPv.empty()) h += " &nbsp; <a href='pplayed:" + P_ + "' style='color:#e0443a'>\u25B6 Show me what goes wrong</a>";
			h += "</p><p style='color:#888'>Green arrow: the better move. Red arrow: what was played.</p>";
		}
		h += QString("<p><a href='more:' style='color:#9aa5b1'>") + (fullDetail ? "\u25BE Hide the full explanation" : "\u25B8 Show the full explanation") + "</a></p>";
		if (!fullDetail) return h;
		if (special && !r.special.empty()) h += cssBox(r.cls == "Brilliant" ? "#12343a" : "#1c2b45", "<b style='color:" + col + "'>" + (r.cls == "Brilliant" ? "\u2728 Why this is brilliant" : "\u2B50 Why this is great") + "</b><br>" + E(r.special));
		if (r.cls == "Book" && !r.special.empty()) h += cssBox("#33291c", "<b style='color:#c8a46e'>\U0001F4D6 Opening theory</b><br>" + E(r.special) + (r.openingIdea.empty() ? "" : "<br>" + E(r.openingIdea)));
		// the opponent had just erred and this move did not punish it
		if (ply > 0 && has[ply - 1] && reviews[ply - 1].mover != r.mover && reviews[ply - 1].drop >= 10 && !r.isBest && r.drop >= 5)
			h += "<p style='color:#6cbf3c'>\U0001F4A1 The previous move (" + E(moveLabel(reviews[ply - 1])) + ") was a " + Q(reviews[ply - 1].cls).toLower() + " - this was the moment to punish it.</p>";
		if (ply > 0 && has[ply - 1] && reviews[ply - 1].mover != r.mover && reviews[ply - 1].cls == "Blunder" && r.isBest && r.drop < 1)
			h += "<p style='color:#6cbf3c'>\U0001F4A1 Your opponent blundered on the previous move and you found the punishment.</p>";
		if (!r.threatsBefore.empty() && (bad || special))
			h += "<p style='color:#e6b800'>\u26A0 <b>Before this move</b>, the opponent " + E(r.threatsBefore[0]) + ".</p>";
		h += "<table width='100%' cellspacing='0' cellpadding='4' bgcolor='#232b34'><tr><td width='55' style='color:#aaa'>Before</td><td>" + E(r.evalBeforePlain) + "</td></tr>"
		     "<tr><td style='color:#aaa'>After</td><td><b>" + E(r.evalAfterPlain) + "</b>";
		if (r.drop >= 1) h += QString(" <span style='color:%1'>(%2% less chance to win)</span>").arg(col).arg((int)std::lround(r.drop));
		h += "</td></tr></table>";
		auto head = [&](const QString &t, const char *c) { h += QString("<h3 style='color:%1; margin-bottom:2px'>%2</h3>").arg(c, t); };
		auto list = [&](const std::vector<std::string> &v) {
			if (v.empty()) return;
			h += "<ul style='margin-top:2px'>";
			for (auto &l : v) h += "<li>" + E(l) + "</li>";
			h += "</ul>";
		};
		head(bad ? "Why this move is a problem" : "Why this move is good", bad ? "#ef8a17" : "#6cbf3c");
		list(r.why);
		if (!bad) list(r.idea);
		if (!r.what.empty()) { head("What happened on the board", "#e6b800"); list(r.what); }
		head("About the better move", "#6cbf3c");
		if (!r.isBest && r.drop >= 2 && !r.bestSan.empty()) h += "<p style='font-size:17px'><b>" + E(r.bestSan) + "</b></p>";
		else h += "<p>You found it, or something practically as good.</p>";
		list(r.fix);
if (!r.threatsAfter.empty() && ply + 1 <= (int)moves.size())
			h += "<p style='color:#e6b800'>\u26A0 <b>Watch out next:</b> after this move the opponent " + E(r.threatsAfter[0]) + ".</p>";
		if (!r.betterWalk.empty() || !r.compare.empty()) head("Why the better move works", "#78b7f0");
		if (bad && !r.compare.empty()) {
			h += "<p style='margin-bottom:2px'><b>Your move compared with " + E(r.bestSan) + "</b></p><table width='100%' cellspacing='0' cellpadding='4' bgcolor='#232b34'>"
			     "<tr><td style='color:#8e9ba8'>After the move</td><td style='color:#8e9ba8'>" + E(r.san) + "</td><td style='color:#8e9ba8'>" + E(r.bestSan) + "</td></tr>";
			for (auto &c : r.compare) h += "<tr><td>" + E(c.label) + "</td><td style='color:" + (c.verdict > 0 ? "#f08a7e" : "#8fd07a") + "'>" + E(c.played) + "</td><td style='color:" + (c.verdict > 0 ? "#8fd07a" : "#f08a7e") + "'>" + E(c.best) + "</td></tr>";
			h += "</table>";
		}
		auto walk = [&](const char *title, const std::vector<std::string> &v, const char *color) {
			if (v.empty()) return;
			h += QString("<p style='margin-bottom:2px'><b style='color:%1'>%2</b></p><ul style='margin-top:2px'>").arg(color, title);
			for (auto &l : v) h += "<li>" + E(l) + "</li>";
			h += "</ul>";
		};
		if (bad) walk("How this move gets punished, step by step", r.punishWalk, "#f08a7e");
		if (bad || r.drop >= 2) walk("The better line, step by step", r.betterWalk, "#8fd07a");
		head("What to learn from this position", "#b79cf0");
		if (bad && !r.theme.empty()) {
			Concept k = conceptFor(r.theme);
			h += cssBox("#1f2d3d", "<b style='color:#78b7f0'>The idea: " + E(k.name) + "</b><br>" + E(k.idea) + "<br><br><b>How to spot it:</b> " + E(k.spot) + "<br><b>Habit to build:</b> " + E(k.habit));
		}
		if (!r.lesson.empty())
			h += cssBox("#1f3129", "<b style='color:#8cc152'>\U0001F393 Lesson</b><br>" + E(r.lesson));
		if (!r.think.empty() && bad) h += cssBox("#2b2540", "<b style='color:#b79cf0'>\U0001F9E0 Ask yourself next time</b><br>" + E(r.think));
		// alternatives and variations
		if (!r.alts.empty() && (bad || r.drop >= 2 || special)) {
			h += "<p style='margin-bottom:2px'><b>Other good moves</b> <span style='color:#888'>(click to preview)</span></p><ul style='margin-top:2px'>";
			for (size_t k = 0; k < r.alts.size() && k < 3; k++) {
				auto &al = r.alts[k];
				h += "<li><a href='palt:" + P_ + ":" + QString::number(k) + "' style='color:#78b7f0'><b>" + E(al.san) + "</b></a> (" + Q(fmtEval(whitePov(al.score, r.mover))) + ")" + (al.idea.empty() ? "" : " \u2013 " + E(al.idea)) + "</li>";
			}
			h += "</ul>";
		}
		if (bad && !r.best.null()) {
			h += "<p><a href='best:" + P_ + "' style='color:#888'>Show/hide arrows</a></p>";
		} else if (!r.isBest && r.drop >= 2 && !r.bestSan.empty()) h += "<p><a href='pbest:" + P_ + "' style='color:#78b7f0'>\u25B6 Preview the engine's line</a></p>";
		else if (special && !r.bestPv.empty()) h += "<p><a href='pbest:" + P_ + "' style='color:#78b7f0'>\u25B6 Replay the main line</a></p>";
		if (!r.openingName.empty() && r.cls != "Book" && (ply < 24))
			h += "<p style='color:#c8a46e'>\U0001F4D6 Opening: <b>" + E(r.openingName) + "</b>" + (r.openingIdea.empty() ? "" : " \u2013 " + E(r.openingIdea)) + "</p>";
		h += "<p style='color:#888'>Want to know more? Ask the coach: <a href='ask:" + P_ + "' style='color:#888'>open the Ask the Coach tab</a></p>";
		if (termsCheck->isChecked() && !r.terms.empty() && level != Level::Advanced) {
			h += "<p style='margin-bottom:2px'><b style='color:#9aa5b1'>\U0001F4D6 Terms used</b></p><ul style='margin-top:2px; color:#b8c0c8'>";
			for (auto &t : r.terms)
				for (auto &g : glossary())
					if (t == g.title) h += "<li><b>" + Q(g.title).toHtmlEscaped() + "</b> \u2013 " + Q(g.text).toHtmlEscaped() + "</li>";
			h += "</ul>";
		}
		return h;
	}

	QString storyHtml() {
		const View M = view(tree.mainLine());
		const auto &moves = M.moves; const auto &pos = M.pos; const auto &reviews = M.reviews; const auto &has = M.has; const auto &evalW = M.evalW;
		QString h = "<h3>The story of the game</h3>";
		auto nm = [&](int c) { std::string k = c == WHITE ? "White" : "Black"; return tags.count(k) && tags[k] != "?" ? tags[k] : colorName(c); };
		int fm = ((int)moves.size() + 1) / 2;
		Status st = pos.back().status();
		QString res;
		if (st == Status::Checkmate) res = E(nm(pos.back().stm == WHITE ? BLACK : WHITE)) + " won by checkmate on move " + QString::number(fm) + ".";
		else if (result == "1-0" || result == "0-1") res = E(nm(result == "1-0" ? WHITE : BLACK)) + " won the game (resignation or time) after " + QString::number(fm) + " moves.";
		else if (result == "1/2-1/2" || st != Status::Ongoing) res = "The game ended in a draw after " + QString::number(fm) + " moves.";
		else res = "The game (" + QString::number(fm) + " moves so far) is not finished.";
		h += "<p>" + res + "</p>";
		// decisive moment
		std::vector<double> w;
		double lastv = 50;
		for (auto &e : evalW) { if (e) lastv = winPct(*e); w.push_back(lastv); }
		int dec = -1;
		for (int i = (int)w.size() - 1; i >= 1; i--) {
			bool ok = true;
			for (int j = i; j < (int)w.size(); j++) if (std::fabs(w[j] - 50) < 30 || (w[j] > 50) != (w[i] > 50)) { ok = false; break; }
			if (!ok) break;
			dec = i;
		}
		if (dec >= 1 && dec < (int)w.size() - 1)
			h += "<p>\u2696 The game was effectively decided around <a href='ply:" + QString::number(dec - 1) + "' style='color:#78b7f0'>" + E(moveLabel(reviews[dec - 1])) + "</a> - from there " +
			     E(nm(w[dec] > 50 ? WHITE : BLACK)) + " had a winning position.</p>";
		// first slips
		QString slips;
		for (int c = 0; c < 2; c++)
			for (size_t i = 0; i < moves.size(); i++)
				if (has[i] && reviews[i].mover == c && reviews[i].drop >= 5) {
					slips += "<li>" + E(nm(c)) + "'s first slip: <a href='ply:" + QString::number(i) + "' style='color:" + clsCol(reviews[i].cls).name() + "'>" + E(moveLabel(reviews[i])) +
					         "</a> (" + Q(reviews[i].cls).toLower() + ")</li>";
					break;
				}
		if (!slips.isEmpty()) h += "<ul>" + slips + "</ul>";
		// turning points
		std::vector<int> big;
		for (size_t i = 0; i < moves.size(); i++) if (has[i] && reviews[i].drop >= 10) big.push_back((int)i);
		std::sort(big.begin(), big.end(), [&](int a, int b) { return reviews[a].drop > reviews[b].drop; });
		if (!big.empty()) {
			h += "<p><b>Turning points</b></p><ul>";
			for (size_t k = 0; k < big.size() && k < 4; k++) {
				const Review &r = reviews[big[k]];
				h += "<li><a href='ply:" + QString::number(big[k]) + "' style='color:" + clsCol(r.cls).name() + "'>" + E(moveLabel(r)) + Q(clsSymbol(r.cls)) + "</a> \u2013 " +
				     QString("%1 went from %2 to %3. ").arg(E(nm(r.mover)), Q(chanceWords(r.wpBest)), Q(chanceWords(r.wpPlayed))) + E(r.summary) + "</li>";
			}
			h += "</ul>";
		}
		// missed punishments
		QString missed;
		int cntMissed = 0;
		for (size_t i = 1; i < moves.size() && cntMissed < 3; i++)
			if (has[i] && has[i - 1] && reviews[i].mover != reviews[i - 1].mover && reviews[i - 1].drop >= 10 && reviews[i].drop >= 10 && !reviews[i].bestSan.empty()) {
				missed += "<li>After <a href='ply:" + QString::number(i - 1) + "' style='color:#78b7f0'>" + E(moveLabel(reviews[i - 1])) + "</a>, " + E(nm(reviews[i].mover)) + " played " + E(reviews[i].san) +
				          " instead of <b>" + E(reviews[i].bestSan) + "</b> and let the chance go.</li>";
				cntMissed++;
			}
		if (!missed.isEmpty()) h += "<p><b>Missed chances</b> (your opponent erred and the punishment was not found)</p><ul>" + missed + "</ul>";
		return h;
	}

	QString summaryHtml() {
		const View M = view(tree.mainLine());
		const auto &moves = M.moves; const auto &reviews = M.reviews; const auto &has = M.has;
		int done = 0;
		for (auto c : has) done += c;
		if (!done) return "<p>No analysed moves yet \u2013 press <b>Review game</b>.</p>";
		QString h = storyHtml() + "<h3>Accuracy &amp; patterns</h3>";
		std::vector<const Review *> all;
		for (size_t i = 0; i < moves.size(); i++) if (has[i]) all.push_back(&reviews[i]);
		for (int c = 0; c < 2; c++) {
			std::map<std::string, int> cnt;
			double acc = 0, cpl = 0;
			int n = 0;
			double phA[3] = {0, 0, 0};
			int phN[3] = {0, 0, 0};
			std::vector<int> bad;
			std::map<std::string, int> th;
			for (size_t i = 0; i < moves.size(); i++) {
				if (!has[i] || reviews[i].mover != c) continue;
				auto &r = reviews[i];
				cnt[r.cls]++;
				acc += r.accuracy();
				cpl += r.cpLoss;
				n++;
				int ph = phaseOf(r.before);
				phA[ph] += r.accuracy();
				phN[ph]++;
				if (r.drop >= 10) bad.push_back((int)i);
				if (r.drop >= 5 && !r.theme.empty()) th[r.theme]++;
			}
			if (!n) continue;
			std::string who = tags.count(c == WHITE ? "White" : "Black") ? tags[c == WHITE ? "White" : "Black"] : colorName(c);
			h += "<p style='font-size:15px'><b>" + Q(colorName(c)).toHtmlEscaped() + "</b> (" + Q(who).toHtmlEscaped() + ") \u2013 accuracy <b>" + QString::number(gameAccuracy(all, c), 'f', 1) + "%</b>, avg. centipawn loss " +
			     QString::number((int)(cpl / n)) + "<br>";
			h += "<span style='color:#1bb3c9'>" + QString::number(cnt["Brilliant"]) + " brilliant</span> \u2022 <span style='color:#5c9bf5'>" + QString::number(cnt["Great"]) + " great</span> \u2022 <span style='color:#8cc152'>" + QString::number(cnt["Best"] + cnt["Excellent"]) + " best/excellent</span> \u2022 " + QString::number(cnt["Book"]) + " book \u2022 " + QString::number(cnt["Good"]) + " good \u2022 <span style='color:#e6b800'>" +
			     QString::number(cnt["Inaccuracy"]) + (cnt["Inaccuracy"] == 1 ? " inaccuracy" : " inaccuracies") + "</span> \u2022 <span style='color:#ef8a17'>" + QString::number(cnt["Mistake"]) + (cnt["Mistake"] == 1 ? " mistake" : " mistakes") + "</span> \u2022 <span style='color:#e0443a'>" +
			     QString::number(cnt["Blunder"]) + (cnt["Blunder"] == 1 ? " blunder" : " blunders") + " \u2022 <span style='color:#d96bb0'>" + QString::number(cnt["Miss"]) + " missed</span>" + "</span><br>";
			static const char *pn[] = {"Opening", "Middlegame", "Endgame"};
			QStringList ps;
			for (int i = 0; i < 3; i++) if (phN[i]) ps << QString("%1 %2%").arg(pn[i]).arg((int)(phA[i] / phN[i]));
			h += "<span style='color:#aaa'>" + ps.join(" \u2022 ") + "</span></p>";
			if (!bad.empty()) {
				std::sort(bad.begin(), bad.end(), [&](int a, int b) { return reviews[a].drop > reviews[b].drop; });
				h += "<p>Critical moments: ";
				for (size_t i = 0; i < bad.size() && i < 4; i++)
					h += "<a href='ply:" + QString::number(bad[i]) + "' style='color:" + clsCol(reviews[bad[i]].cls).name() + "'>" + Q(moveLabel(reviews[bad[i]])).toHtmlEscaped() + "</a>" + (i + 1 < std::min<size_t>(bad.size(), 4) ? ", " : "");
				h += "</p>";
			}
			std::vector<std::pair<int, std::string>> ord;
			for (auto &kv : th) ord.push_back({kv.second, kv.first});
			std::sort(ord.rbegin(), ord.rend());
			if (!ord.empty()) {
				h += "<p><b>What to work on</b></p><ul>";
				for (size_t i = 0; i < ord.size() && i < 3; i++) {
					std::string a = themeAdvice(ord[i].second);
					if (!a.empty()) h += "<li>" + Q(a).toHtmlEscaped() + " <span style='color:#888'>(" + QString::number(ord[i].first) + "\u00D7)</span></li>";
				}
				h += "</ul><p><b>Training plan for " + Q(colorName(c)).toHtmlEscaped() + "</b></p><ul>";
				for (size_t i = 0; i < ord.size() && i < 2; i++)
					for (auto &d : themeDrill(ord[i].second)) h += "<li>" + E(d) + "</li>";
				h += "</ul>";
			} else h += "<p style='color:#8cc152'>Clean game \u2013 no significant errors. Nice!</p>";
		}
		h += "<h3>Next steps</h3><ul><li><a href='retry:0' style='color:#78b7f0'>\u25B6 Retry your mistakes from this game as puzzles</a></li>";
		for (auto &r : prog.recommendations()) {
			QString link;
			if (r.action == "lesson") link = " <a href='lesson:" + Q(r.arg) + "' style='color:#78b7f0'>Open lesson \u25B6</a>";
			if (r.action == "puzzles") link = " <a href='puzzles:" + Q(r.arg) + "' style='color:#78b7f0'>Start puzzles \u25B6</a>";
			h += "<li><b>" + E(r.title) + "</b> \u2013 " + E(r.detail) + link + "</li>";
		}
		h += "</ul>";
		return h;
	}

	// ------------------------------------------------------------- files
	QDialog *makeImportDialog(const QString &initial, QPlainTextEdit **editOut, QComboBox **sideOut) {
		auto *d = new QDialog(this);
		d->setWindowTitle("Paste FEN or PGN");
		d->resize(640, 440);
		auto *v = new QVBoxLayout(d);
		auto *intro = new QLabel("Paste a <b>FEN</b> position or a complete <b>PGN</b> game. The coach works out which one it is.");
		intro->setWordWrap(true);
		v->addWidget(intro);
		auto *edit = new QPlainTextEdit;
		edit->setPlaceholderText("1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 ...\n\nor\n\nr1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3");
		v->addWidget(edit, 1);
		auto *info = new QLabel;
		info->setWordWrap(true);
		v->addWidget(info);
		auto *row = new QHBoxLayout;
		auto *side = new QComboBox;
		side->addItem("I played neither side", -1);
		side->addItem("I played White", (int)WHITE);
		side->addItem("I played Black", (int)BLACK);
		side->setToolTip("Only games you played count toward your progress");
		auto *clip = new QPushButton("Paste from clipboard");
		auto *cancel = new QPushButton("Cancel");
		auto *load = new QPushButton("Load");
		load->setObjectName("primary");
		load->setDefault(true);
		row->addWidget(side);
		row->addWidget(clip);
		row->addStretch(1);
		row->addWidget(cancel);
		row->addWidget(load);
		v->addLayout(row);
		auto check = [edit, info, load, side] {
			Import im = parseImport(S(edit->toPlainText()));
			load->setEnabled(im.kind != Import::None);
			side->setVisible(im.kind == Import::Pgn);
			bool empty = edit->toPlainText().trimmed().isEmpty();
			info->setText(im.kind != Import::None ? "<span style='color:#8fd07a'>\u2714 " + Q(im.summary).toHtmlEscaped() + "</span>"
			                                      : "<span style='color:" + QString(empty ? "#8e9ba8" : "#f08a7e") + "'>" + Q(im.error).toHtmlEscaped() + "</span>");
		};
		connect(edit, &QPlainTextEdit::textChanged, d, check);
		connect(clip, &QPushButton::clicked, d, [edit] { edit->setPlainText(QApplication::clipboard()->text()); });
		connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
		connect(load, &QPushButton::clicked, d, &QDialog::accept);
		edit->setPlainText(initial);
		check();
		*editOut = edit;
		*sideOut = side;
		return d;
	}
	void importDialog(const QString &initial = QString()) {
		QPlainTextEdit *edit;
		QComboBox *side;
		std::unique_ptr<QDialog> d(makeImportDialog(initial, &edit, &side));
		if (d->exec() != QDialog::Accepted) return;
		Import im = parseImport(S(edit->toPlainText()));
		if (im.kind != Import::None) loadImport(im, side->currentData().toInt());
	}
	void loadPgnFile() {
		QString f = QFileDialog::getOpenFileName(this, "Open PGN", QString(), "PGN files (*.pgn);;All files (*)");
		if (f.isEmpty()) return;
		QFile file(f);
		if (!file.open(QIODevice::ReadOnly)) { QMessageBox::warning(this, "PGN", "Could not open the file."); return; }
		importDialog(QString::fromUtf8(file.readAll())); // preview, pick your side, load
	}
	std::string pgnText() { // the original game (side lines are not exported)
		View v = view(tree.mainLine());
		std::ostringstream o;
		auto tg = tags;
		tg["Result"] = result;
		for (auto k : {"Event", "Site", "Date", "Round", "White", "Black", "Result"}) o << "[" << k << " \"" << (tg.count(k) ? tg[k] : std::string("?")) << "\"]\n";
		if (start.fen() != Position().fen()) o << "[SetUp \"1\"]\n[FEN \"" << start.fen() << "\"]\n";
		o << "\n";
		Position p = start;
		bool first = true;
		for (auto &m : v.moves) {
			if (p.stm == WHITE) o << p.full << ". ";
			else if (first) o << p.full << "... ";
			o << p.san(m) << " ";
			p = p.after(m);
			first = false;
		}
		o << result << "\n";
		return o.str();
	}
	void savePgn(bool annotated) {
		QString f = QFileDialog::getSaveFileName(this, "Save PGN", annotated ? "annotated.pgn" : "game.pgn", "PGN files (*.pgn)");
		if (f.isEmpty()) return;
		View v = view(tree.mainLine());
		bool all = !v.moves.empty();
		for (auto c : v.has) if (!c) all = false;
		if (annotated && !all) { QMessageBox::information(this, "Annotated PGN", "Run 'Review game' first so every move is analysed."); return; }
		if (annotated) {
			Game g;
			g.tags = tags;
			g.start = start;
			g.moves = v.moves;
			g.result = result;
			if (start.fen() != Position().fen()) { g.tags["SetUp"] = "1"; g.tags["FEN"] = start.fen(); }
			writeAnnotatedPgn(S(f), g, v.reviews);
		} else {
			std::ofstream o(S(f));
			o << pgnText();
		}
	}
};

void MainWindow::importDialogForTest(const QString &text, const QString &shotPath) {
	QPlainTextEdit *edit;
	QComboBox *side;
	std::unique_ptr<QDialog> d(makeImportDialog(text, &edit, &side));
	d->show();
	QCoreApplication::processEvents();
	d->grab().save(shotPath);
}

int main(int argc, char **argv) {
	for (int i = 1; i < argc; i++)
		if (std::string(argv[i]) == "--version") { std::printf("chesscoach-gui %s\n", CHESSCOACH_VERSION); std::fflush(stdout); return 0; }
	QApplication app(argc, argv);
	app.setApplicationName("chesscoach");
	app.setApplicationVersion(CHESSCOACH_VERSION);
	app.setDesktopFileName("chesscoach"); // lets Wayland compositors find the icon
	theme::apply(app);

	QString engine, shot, pgn, selftest;
	QStringList args = app.arguments();
	for (int i = 1; i < args.size(); i++) {
		if (args[i] == "--engine" && i + 1 < args.size()) engine = args[++i];
		else if (args[i] == "--shot" && i + 1 < args.size()) shot = args[++i];
		else if (args[i] == "--pgn" && i + 1 < args.size()) pgn = args[++i];
		else if (args[i] == "--selftest" && i + 1 < args.size()) selftest = args[++i];
	}
	MainWindow w(engine);
	w.show();

	auto waitFor = [&](std::function<bool()> cond, int ms) {
		QElapsedTimer t;
		t.start();
		while (!cond() && t.elapsed() < ms) { QCoreApplication::processEvents(QEventLoop::AllEvents, 50); QThread::msleep(20); }
	};
	auto save = [&](const QString &path) {
		QCoreApplication::processEvents();
		w.grab().save(path);
	};
	if (!pgn.isEmpty() && !shot.isEmpty()) { // headless review + screenshot
		waitFor([&] { return w.engineReady(); }, 10000);
		QFile f(pgn);
		f.open(QIODevice::ReadOnly);
		w.loadPgnText(QString::fromUtf8(f.readAll()));
		waitFor([&] { return !w.busy(); }, 120000);
		QThread::msleep(300);
		QCoreApplication::processEvents();
		if (args.contains("--summary")) { w.resize(1240, 1700); QCoreApplication::processEvents(); QThread::msleep(200); }
		else { if (args.contains("--tall")) w.resize(1240, 1900); w.gotoPly(w.firstBadMove()); }
		save(shot);
		return 0;
	}
	if (selftest == "tabs" && !shot.isEmpty()) {
		waitFor([&] { return w.engineReady(); }, 10000);
		w.resize(1300, 820);
		w.learn()->openLesson("b8-forks");
		w.tabWidget()->setCurrentIndex(1);
		QCoreApplication::processEvents();
		save(shot + "_learn.png");
		w.train()->startTheme("fork", 3);
		w.tabWidget()->setCurrentIndex(2);
		QCoreApplication::processEvents();
		save(shot + "_train.png");
		w.quiz()->begin("mixed", 5);
		w.tabWidget()->setCurrentIndex(3);
		QCoreApplication::processEvents();
		save(shot + "_quiz.png");
		w.tabWidget()->setCurrentIndex(4);
		w.askTab()->ask("What should I play here?");
		waitFor([&] { return false; }, 6000);
		w.askTab()->ask("What is a pin?");
		w.askTab()->ask("Is e4 a good move?");
		waitFor([&] { return false; }, 6000);
		save(shot + "_ask.png");
		w.progressTab()->refresh();
		w.tabWidget()->setCurrentIndex(5);
		QCoreApplication::processEvents();
		save(shot + "_progress.png");
		return 0;
	}
	if (selftest == "train" && !shot.isEmpty()) {
		waitFor([&] { return w.engineReady(); }, 10000);
		w.tabWidget()->setCurrentIndex(2);
		w.train()->startTheme("mateIn1", 2);
		w.train()->selfTestWrong();
		QCoreApplication::processEvents();
		save(shot + "_wrong.png");
		w.train()->selfTestSolve();
		waitFor([&] { return false; }, 800);
		bool ok = w.train()->selfTestSolved();
		save(shot + "_solved.png");
		fprintf(stderr, "puzzle solved by handler: %s\n", ok ? "yes" : "NO");
		return ok ? 0 : 1;
	}
	if (selftest == "endless" && !shot.isEmpty()) {
		waitFor([&] { return w.engineReady(); }, 10000);
		w.tabWidget()->setCurrentIndex(Services::TrainT);
		int ok = 0;
		for (int d = 0; d < 3; d++) {
			w.train()->setEndless(true, d);
			waitFor([&] { return w.train()->hasGeneratedPuzzle(); }, 240000);
			if (!w.train()->hasGeneratedPuzzle()) continue;
			w.train()->selfTestWrong();
			waitFor([&] { return false; }, 2500);
			save(shot + QString("_%1_wrong.png").arg(d));
			for (int i = 0; i < 6 && !w.train()->selfTestSolved(); i++) { w.train()->selfTestSolve(); waitFor([&] { return false; }, 700); }
			save(shot + QString("_%1_solved.png").arg(d));
			ok += w.train()->selfTestSolved();
		}
		w.train()->setEndless(false);
		fprintf(stderr, "endless selftest: %d/3 difficulties generated and solved\n", ok);
		return ok == 3 ? 0 : 1;
	}
	if (selftest == "nav" && !shot.isEmpty()) { // variations never damage the original game
		waitFor([&] { return w.engineReady(); }, 10000);
		int fails = 0;
		auto expect = [&](bool ok, const char *what) { if (!ok) { fails++; fprintf(stderr, "FAIL: %s\n", what); } };
		w.loadPgnText("[White \"A\"]\n[Black \"B\"]\n\n1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7 *");
		waitFor([&] { return !w.busy(); }, 120000);
		auto orig = w.originalMoves();
		w.gotoPly(4);
		std::string at4 = w.shownFen();
		w.stepFwdForTest();
		std::string at5 = w.shownFen();
		w.stepBackForTest();
		w.playSanForTest("d4");
		expect(w.inVariationNow() && w.originalMoves() == orig, "alternative move keeps the original");
		w.playSanForTest("exd4");
		w.playSanForTest("Nxd4");
		w.stepBackForTest();
		w.stepBackForTest();
		w.stepFwdForTest();
		expect(w.inVariationNow() && w.moveCount() == 7, "forward inside a side line");
		w.playSanForTest("d6"); // nested branch
		expect(w.inVariationNow() && w.originalMoves() == orig, "nested side line");
		waitFor([&] { return w.hasReviewAt(5); }, 60000);
		expect(w.hasReviewAt(5), "side line move gets explained");
		save(shot + "_variation.png");
		w.returnForTest();
		expect(!w.inVariationNow() && w.shownFen() == at4 && w.moveCount() == 10, "return to game");
		w.stepFwdForTest();
		expect(w.shownFen() == at5, "forward follows the original after returning");
		w.gotoPly(10);
		w.playSanForTest("Re1"); // beyond the last move
		expect(w.inVariationNow() && w.originalMoves() == orig, "move after the end stays a side line");
		w.undoForTest();
		w.undoForTest(); // must refuse: the original is protected
		expect(w.originalMoves() == orig && w.moveCount() == 10, "undo cannot touch the original");
		w.gotoPly(4);
		w.playSanForTest("Bc4");
		w.deleteForTest();
		expect(!w.inVariationNow() && w.originalMoves() == orig && w.shownFen() == at4, "delete side line");
		w.gotoPly(0);
		expect(w.moveCount() == 10, "home keeps the game");
		w.loadPgnText("r1bqkbnr/pppp1ppp/2n5/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR b KQkq - 3 3");
		expect(w.moveCount() == 0 && w.shownFen().rfind("r1bqkbnr", 0) == 0, "paste FEN");
		w.playSanForTest("g6");
		expect(w.moveCount() == 1, "move from a pasted position");
		w.importDialogForTest("1. e4 e5 2. Qh5 Nc6", shot + "_paste.png");
		// play mode: undo and finished-game handling
		w.forceNewGame(WHITE);
		w.selfPlay("e4");
		waitFor([&] { return w.moveCount() >= 2; }, 20000);
		w.undoForTest();
		expect(w.moveCount() == 0, "play mode undo takes back both moves");
		w.selfPlay("d4");
		w.forceNewGame(BLACK); // reset while the engine is thinking
		waitFor([&] { return w.moveCount() >= 1; }, 20000);
		waitFor([&] { return false; }, 1500);
		expect(w.moveCount() == 1, "stale engine reply ignored after reset");
		fprintf(stderr, "navigation selftest: %s\n", fails ? "FAILED" : "ok");
		return fails ? 1 : 0;
	}
	if (selftest == "v24" && !shot.isEmpty()) { // lessons, drills, repetition and session restore
		waitFor([&] { return w.engineReady(); }, 10000);
		int fails = 0;
		auto expect = [&](bool ok, const char *what) { if (!ok) { fails++; fprintf(stderr, "FAIL: %s\n", what); } };
		w.tabWidget()->setCurrentIndex(Services::LearnT);
		int challenges = 0;
		for (auto &l : allLessons())
			for (int p = 0; p < (int)l.pages.size(); p++) {
				if (l.pages[p].kind != LPage::Challenge) continue;
				w.learn()->openLesson(l.id);
				w.learn()->selfTestPage(p);
				expect(w.learn()->selfTestChallenge(), "challenge can be solved on the board");
				challenges++;
			}
		w.learn()->openLesson("b8-forks");
		w.learn()->selfTestPage(2);
		QCoreApplication::processEvents();
		w.grab().save(shot + "_learn.png");
		w.forceNewGame(WHITE);
		for (const char *m : {"Nf3", "Ng1", "Nf3", "Ng1"}) { // the engine replies freely
			size_t before = w.moveCount();
			w.selfPlay(m);
			waitFor([&] { return w.moveCount() >= before + 2; }, 20000);
		}
		w.drillForTest(4); // Black to move: the player takes Black
		expect(w.moveCount() == 0, "drill starts from its position");
		w.drillForTest(0);
		w.selfPlay("Ra5+");
		waitFor([&] { return w.moveCount() >= 2; }, 20000);
		expect(w.moveCount() == 2, "drill opponent replies");
		QCoreApplication::processEvents();
		w.grab().save(shot + "_drill.png");
		w.forceNewGame(WHITE);
		w.selfPlay("d4");
		waitFor([&] { return w.moveCount() >= 2; }, 20000);
		std::string fen = w.shownFen();
		w.drillForTest(1); // drills do not overwrite the saved game
		w.resumeForTest();
		expect(w.shownFen() == fen && w.moveCount() == 2, "session resumes");
		w.tabWidget()->setCurrentIndex(Services::PlayTab);
		w.loadPgnText("1. e4 e5 2. Qh5 Nc6 3. Qxe5+ Nxe5 0-1", WHITE);
		waitFor([&] { return !w.busy(); }, 120000);
		w.gotoPly(5);
		QCoreApplication::processEvents();
		expect(w.panelText().contains("Play this instead") && !w.panelText().contains("Why this move is a problem"), "short explanation first");
		w.grab().save(shot + "_short.png");
		w.toggleDetailForTest();
		expect(w.panelText().contains("Why this move is a problem"), "full explanation on request");
		w.toggleDetailForTest();
		w.forceNewGame(WHITE);
		w.explainForTest();
		expect(w.panelText().contains("What is going on here"), "explain this position");
		w.grab().save(shot + "_explain.png");
		fprintf(stderr, "v24 selftest: %d challenges, %s\n", challenges, fails ? "FAILED" : "ok");
		return fails ? 1 : 0;
	}
	if (selftest == "play" && !shot.isEmpty()) {
		waitFor([&] { return w.engineReady(); }, 10000);
		w.forceNewGame(WHITE);
		w.selfPlay("e4");
		waitFor([&] { return w.moveCount() >= 2; }, 20000);
		w.selfPlay("Qh5");
		waitFor([&] { return w.hasReviewAt(2); }, 60000);
		QThread::msleep(300);
		save(shot);
		return 0;
	}
	return app.exec();
}
