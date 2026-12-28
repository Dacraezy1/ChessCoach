// ai.hpp - optional Gemini (Google AI Studio) coach. Stockfish supplies the facts, Gemini only explains them.
// No moc needed. The API key is sent in a header, never in the URL.
#pragma once
#include <QtNetwork>
#include <QtWidgets>
#include <functional>

namespace ai {

inline QString base = "https://generativelanguage.googleapis.com/v1beta/";
inline const char *DEF_MODEL = "gemini-3.8-flash";
inline const char *FALLBACK = "gemini-3.5-flash-lite"; // used when the main model is rate limited or busy

inline QString apiKey() {
	QString k = qEnvironmentVariable("GEMINI_API_KEY");
	return k.isEmpty() ? QSettings("chesscoach", "chesscoach").value("aiKey").toString() : k;
}
inline QString model() { return QSettings("chesscoach", "chesscoach").value("aiModel", DEF_MODEL).toString(); }

inline const char *SYSTEM = R"(You are an experienced human chess coach sitting beside your student. You teach thinking, not engine output.
Never justify a move with "the engine prefers it", and do not quote evaluation numbers unless asked. Explain the chess reason: king safety, hanging or overloaded pieces, threats, tactics, piece activity, centre, pawn structure, the plan.
For a move under discussion: first say what idea the student probably had and what is good about it; then the concrete problem, shown with a short line and what each reply achieves; then what the better move does that theirs does not; finish with one question to ask at the board next time.
If two moves are nearly equal, say so honestly instead of calling one a mistake.
The FACTS come from Stockfish and a rules engine. Use only moves, lines and pieces supported by them or directly visible in the FEN. If you cannot tell why a move is better, say that and suggest what to try, never invent a reason.
Talk naturally to "you", in short paragraphs, under 220 words unless asked for more. Match the student's level and language.)";

inline QNetworkRequest request(const QString &path) {
	QNetworkRequest r{QUrl(base + path)};
	r.setRawHeader("x-goog-api-key", apiKey().toUtf8());
	r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	r.setTransferTimeout(90000);
	return r;
}

using Done = std::function<void(bool ok, QString text)>;

inline void generate(QNetworkAccessManager *net, const QString &mdl, const QJsonArray &contents, Done done) {
	QJsonObject body{{"systemInstruction", QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", SYSTEM}}}}}},
	                 {"contents", contents}};
	auto *rep = net->post(request("models/" + mdl + ":generateContent"), QJsonDocument(body).toJson());
	QObject::connect(rep, &QNetworkReply::finished, net, [=] {
		rep->deleteLater();
		int code = rep->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		QJsonObject o = QJsonDocument::fromJson(rep->readAll()).object();
		if ((code == 429 || code == 503) && mdl != FALLBACK) { generate(net, FALLBACK, contents, done); return; }
		if (rep->error() != QNetworkReply::NoError) {
			QString m = o["error"].toObject()["message"].toString(rep->errorString());
			if (code == 429) m = "Free-tier limit reached. Wait a little (daily limits reset later) or pick another model.\n\n" + m;
			done(false, m);
			return;
		}
		QString text;
		for (auto p : o["candidates"].toArray().at(0).toObject()["content"].toObject()["parts"].toArray())
			if (!p.toObject()["thought"].toBool()) text += p.toObject()["text"].toString();
		if (text.isEmpty()) done(false, "Gemini returned no text. Try again or choose another model.");
		else done(true, mdl == ai::model() ? text : text + "\n\n*(answered by " + mdl + ")*");
	});
}

// Chat panel that stays beside the board.
class Dock : public QDockWidget {
  public:
	// supplies the facts for the position on screen; label is empty if they are not ready (facts then holds the reason)
	std::function<void(std::function<void(QString label, QString facts)>)> gather;

	explicit Dock(QWidget *parent) : QDockWidget("AI Coach (Gemini)", parent) {
		auto *w = new QWidget;
		auto *v = new QVBoxLayout(w);
		log = new QTextBrowser;
		log->setOpenLinks(false);
		log->setMinimumWidth(320);
		v->addWidget(log, 1);
		auto *g = new QGridLayout;
		const char *quick[] = {"Explain the last move", "What's my plan here?", "What is my opponent up to?", "Quiz me on this position"};
		for (int i = 0; i < 4; i++) {
			auto *b = new QPushButton(quick[i]);
			QString q = quick[i];
			connect(b, &QPushButton::clicked, this, [this, q] { ask(q); });
			g->addWidget(b, i / 2, i % 2);
		}
		v->addLayout(g);
		input = new QLineEdit;
		input->setPlaceholderText("Ask your coach anything, then press Enter");
		connect(input, &QLineEdit::returnPressed, this, [this] { ask(input->text()); });
		v->addWidget(input);
		auto *row = new QHBoxLayout;
		auto *set = new QPushButton("API key / model\u2026");
		auto *clr = new QPushButton("Clear chat");
		connect(set, &QPushButton::clicked, this, [this] { settings(); });
		connect(clr, &QPushButton::clicked, this, [this] { if (busy) return; history = {}; md.clear(); show_(""); });
		row->addWidget(set);
		row->addWidget(clr);
		v->addLayout(row);
		setWidget(w);
		show_("*Ask about the position on the board. Facts come from Stockfish; Gemini explains them. "
		      "Questions and positions are sent to Google, and free-tier data may be used to improve its products.*");
	}
	bool isBusy() const { return busy; }
	QString transcript() const { return md; }

	void ask(const QString &q) {
		show();
		if (auto *t = qobject_cast<QTabWidget *>(parentWidget() ? parentWidget()->parentWidget() : nullptr)) t->setCurrentWidget(this);
		if (busy || q.trimmed().isEmpty()) return;
		if (apiKey().isEmpty()) settings();
		if (apiKey().isEmpty() || !gather) return;
		busy = true;
		input->clear();
		show_("*Thinking\u2026*");
		gather([this, q](QString label, QString facts) {
			if (label.isEmpty()) { busy = false; show_("*" + facts + "*"); return; }
			auto turn = [](const char *role, const QString &t) { return QJsonObject{{"role", role}, {"parts", QJsonArray{QJsonObject{{"text", t}}}}}; };
			QJsonArray send = history;
			send.append(turn("user", "FACTS\n" + facts + "\nSTUDENT'S QUESTION: " + q));
			generate(&net, ai::model(), send, [this, q, label, turn](bool ok, QString text) {
				busy = false;
				if (!ok) { input->setText(q); show_("**Could not get an answer:** " + text); return; }
				history.append(turn("user", "(" + label + ") " + q));
				history.append(turn("model", text));
				while (history.size() > 8) history.removeFirst();
				md += "---\n\n**You** (" + label + "): " + q + "\n\n" + text + "\n\n";
				show_("");
			});
		});
	}

	void settings() {
		QSettings st("chesscoach", "chesscoach");
		QDialog d(this);
		d.setWindowTitle("Gemini settings");
		auto *f = new QFormLayout(&d);
		auto *key = new QLineEdit(st.value("aiKey").toString());
		key->setEchoMode(QLineEdit::Password);
		key->setPlaceholderText("from aistudio.google.com/apikey");
		auto *mdl = new QComboBox;
		mdl->setEditable(true);
		mdl->addItems({DEF_MODEL, FALLBACK, "gemini-4-hydrogen"});
		mdl->setCurrentText(model());
		auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
		f->addRow("API key", key);
		f->addRow("Model", mdl);
		if (qEnvironmentVariableIsSet("GEMINI_API_KEY")) f->addRow(new QLabel("GEMINI_API_KEY is set and overrides the saved key."));
		f->addRow(bb);
		connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
		connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
		d.resize(460, d.sizeHint().height());
		if (d.exec() != QDialog::Accepted) return;
		st.setValue("aiKey", key->text().trimmed());
		st.setValue("aiModel", mdl->currentText().trimmed());
		st.sync();
		QFile::setPermissions(st.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	}

  private:
	QTextBrowser *log;
	QLineEdit *input;
	QNetworkAccessManager net;
	QJsonArray history;
	QString md;
	bool busy = false;
	void show_(const QString &tail) {
		log->document()->setMarkdown(md + tail, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
		log->verticalScrollBar()->setValue(log->verticalScrollBar()->maximum());
	}
};
} // namespace ai
