// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CompanionWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

namespace forma {

namespace {
QString S(const char* s) { return QString::fromUtf8(s); }
QString levelFilter() { return S("Forma levels (*.scena *.forma)"); }
bool isLevel(const QString& f) { return f.endsWith(S(".scena"), Qt::CaseInsensitive) || f.endsWith(S(".forma"), Qt::CaseInsensitive); }
} // namespace

CompanionWindow::CompanionWindow() {
    setAcceptDrops(true);
    resize(1000, 760);
    pages_ = new QStackedWidget(this);
    pages_->addWidget(makeStart());
    pages_->addWidget(makeEditor());
    setCentralWidget(pages_);

    QMenu* game = menuBar()->addMenu(S("&Game"));
    game->addAction(S("&New Game…"), QKeySequence::New, this, [this] { newProject(); });
    game->addAction(S("&Open Game…"), QKeySequence::Open, this, [this] { openDialog(); });
    needProject_ << game->addAction(S("&Save"), QKeySequence::Save, this, [this] { save(); });
    game->addSeparator();
    needProject_ << game->addAction(S("&Play"), QKeySequence(S("F5")), this, [this] { play(); });
    needProject_ << game->addAction(S("&Build Game…"), QKeySequence(S("Ctrl+B")), this, [this] { buildDialog(); });
    game->addSeparator();
    game->addAction(S("&Quit"), QKeySequence::Quit, this, &QWidget::close);
    show(GameProject());
    open_ = false;
    pages_->setCurrentIndex(0);
    retitle();
}

CompanionWindow::~CompanionWindow() {
    if (game_) game_->disconnect(this), game_->kill(), game_->waitForFinished(2000);
}

QWidget* CompanionWindow::makeStart() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->addStretch();
    auto* title = new QLabel(S("<h1>Game Creator Companion</h1><p>Levels made in Forma, a HUD made in HTML, CSS and JavaScript:<br>one .exe or .AppImage that is your game.</p>"));
    title->setAlignment(Qt::AlignCenter);
    l->addWidget(title);
    auto* make = new QPushButton(S("New Game…"));
    auto* open = new QPushButton(S("Open Game…"));
    connect(make, &QPushButton::clicked, this, [this] { newProject(); });
    connect(open, &QPushButton::clicked, this, [this] { openDialog(); });
    for (QPushButton* b : {make, open}) b->setMinimumSize(260, 40), l->addWidget(b, 0, Qt::AlignCenter);
    for (const QString& f : QSettings().value(S("companion/recent")).toStringList()) {
        if (!QFileInfo(f).isFile()) continue;
        auto* b = new QPushButton(QFileInfo(f).completeBaseName());
        b->setFlat(true);
        b->setToolTip(f);
        connect(b, &QPushButton::clicked, this, [this, f] { this->open(f); });
        l->addWidget(b, 0, Qt::AlignCenter);
    }
    l->addStretch();
    return w;
}

QWidget* CompanionWindow::makeEditor() {
    auto* split = new QSplitter(Qt::Vertical);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* w = new QWidget;
    scroll->setWidget(w);
    auto* columns = new QHBoxLayout(w);
    auto *left = new QVBoxLayout, *right = new QVBoxLayout;
    columns->addLayout(left, 3), columns->addLayout(right, 2);
    auto field = [this] {
        auto* e = new QLineEdit;
        connect(e, &QLineEdit::textEdited, this, [this] { touched(); });
        return e;
    };

    auto* levels = new QGroupBox(S("Levels"));
    auto* ll = new QVBoxLayout(levels);
    levels_ = new QTableWidget(0, 3);
    levels_->setObjectName(S("levels"));
    levels_->setHorizontalHeaderLabels({S("Name"), S("Title"), S("File")});
    levels_->setSelectionBehavior(QAbstractItemView::SelectRows);
    levels_->verticalHeader()->hide();
    levels_->horizontalHeader()->setStretchLastSection(true);
    levels_->setMinimumHeight(170);
    connect(levels_, &QTableWidget::cellChanged, this, [this](int row, int column) {
        if (filling_ || row >= project_.levels.size()) return;
        GameLevel& l = project_.levels[row];
        const QString text = levels_->item(row, column)->text().trimmed();
        if (column == 0) {
            if (project_.start == l.name) project_.start = text;
            l.name = text;
        } else if (column == 1) {
            l.title = text;
        }
        touched();
        fillLevels();
    });
    ll->addWidget(levels_);
    auto* row = new QHBoxLayout;
    auto button = [&](const char* text, auto f) {
        auto* b = new QPushButton(S(text));
        connect(b, &QPushButton::clicked, this, f);
        row->addWidget(b);
        return b;
    };
    button("Add…", [this] {
        addLevels(QFileDialog::getOpenFileNames(this, S("Add Levels"), project_.levels.isEmpty() ? project_.folder() : QFileInfo(project_.levels.last().file).absolutePath(), levelFilter()));
    });
    button("Edit in Forma", [this] {
        const int k = levels_->currentRow();
        if (k < 0 || k >= project_.levels.size()) return;
        QString forma = QCoreApplication::applicationDirPath() + S("/forma");
#ifdef _WIN32
        forma += S(".exe");
#endif
        if (!QProcess::startDetached(forma, {project_.levels[k].file})) QMessageBox::warning(this, S("Edit in Forma"), S("Forma could not be started: %1").arg(forma));
    });
    button("Up", [this] {
        const int k = levels_->currentRow();
        if (k < 1 || k >= project_.levels.size()) return;
        project_.levels.swapItemsAt(k, k - 1);
        touched(), fillLevels(), levels_->selectRow(k - 1);
    });
    button("Down", [this] {
        const int k = levels_->currentRow();
        if (k < 0 || k + 1 >= project_.levels.size()) return;
        project_.levels.swapItemsAt(k, k + 1);
        touched(), fillLevels(), levels_->selectRow(k + 1);
    });
    button("Remove", [this] {
        const int k = levels_->currentRow();
        if (k < 0 || k >= project_.levels.size()) return;
        if (project_.start == project_.levels[k].name) project_.start.clear();
        project_.levels.removeAt(k);
        touched(), fillLevels();
    });
    row->addStretch();
    ll->addLayout(row);
    auto* first = new QFormLayout;
    start_ = new QComboBox;
    connect(start_, &QComboBox::activated, this, [this] { project_.start = start_->currentText(), touched(); });
    first->addRow(S("Starts with"), start_);
    ll->addLayout(first);
    left->addWidget(levels);

    auto folder = [this, field](QFormLayout* f, const char* label, QLineEdit*& e, bool file, std::initializer_list<QPushButton*> more = {}) {
        e = field();
        auto* h = new QHBoxLayout;
        h->addWidget(e);
        auto* b = new QPushButton(S("Choose…"));
        QLineEdit* edit = e;
        connect(b, &QPushButton::clicked, this, [this, edit, file, label] {
            const QString from = edit->text().isEmpty() ? project_.folder() : edit->text();
            const QString p = file ? QFileDialog::getOpenFileName(this, S(label), from, S("Pictures (*.png *.jpg *.jpeg *.svg *.webp *.ico *.bmp)")) : QFileDialog::getExistingDirectory(this, S(label), from);
            if (!p.isEmpty()) edit->setText(p), touched();
        });
        h->addWidget(b);
        for (QPushButton* m : more) h->addWidget(m);
        f->addRow(S(label), h);
    };
    auto* hud = new QGroupBox(S("HUD"));
    auto* hf = new QFormLayout(hud);
    auto* openUi = new QPushButton(S("Open"));
    connect(openUi, &QPushButton::clicked, this, [this] {
        if (!project_.uiFolder.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(project_.uiFolder));
    });
    folder(hf, "Folder", ui_, false, {openUi});
    page_ = field();
    hf->addRow(S("Page"), page_);
    auto* about = new QLabel(S("HTML, CSS and JavaScript drawn over the game. The page's <b>game</b> object talks to the entities' scripts: game.send, game.on, game.set, game.get. "
                               "Without a folder the game has no HUD."));
    about->setWordWrap(true);
    hf->addRow(about);
    menuFirst_ = new QCheckBox(S("Start in the menu, with the mouse free"));
    connect(menuFirst_, &QCheckBox::toggled, this, [this] { touched(); });
    hf->addRow(menuFirst_);
    left->addWidget(hud);
    auto* snd = new QGroupBox(S("Sounds"));
    auto* sf = new QFormLayout(snd);
    folder(sf, "Folder", sounds_, false);
    auto* what = new QLabel(S("WAV, MP3 and FLAC: a script's self.sound(\"door\") plays door.wav."));
    what->setWordWrap(true);
    sf->addRow(what);
    left->addWidget(snd);
    left->addStretch();

    auto* about2 = new QGroupBox(S("Game"));
    auto* gf = new QFormLayout(about2);
    name_ = field(), version_ = field(), author_ = field();
    name_->setObjectName(S("name"));
    gf->addRow(S("Name"), name_), gf->addRow(S("Version"), version_), gf->addRow(S("Author"), author_);
    folder(gf, "Icon", icon_, true);
    iconView_ = new QLabel;
    gf->addRow(QString(), iconView_);
    right->addWidget(about2);
    auto* look = new QGroupBox(S("Window"));
    auto* wf = new QFormLayout(look);
    width_ = new QSpinBox, height_ = new QSpinBox;
    width_->setRange(320, 16384), height_->setRange(200, 16384);
    auto* size = new QHBoxLayout;
    size->addWidget(width_), size->addWidget(new QLabel(S("×"))), size->addWidget(height_);
    wf->addRow(S("Size"), size);
    fullscreen_ = new QCheckBox(S("Full screen"));
    wf->addRow(fullscreen_);
    quality_ = new QComboBox;
    quality_->addItem(S("High"), S("high")), quality_->addItem(S("Medium"), S("medium")), quality_->addItem(S("Low"), S("low"));
    wf->addRow(S("Graphics"), quality_);
    for (QSpinBox* s : {width_, height_}) connect(s, &QSpinBox::valueChanged, this, [this] { touched(); });
    connect(fullscreen_, &QCheckBox::toggled, this, [this] { touched(); });
    connect(quality_, &QComboBox::activated, this, [this] { touched(); });
    right->addWidget(look);
    auto* body = new QGroupBox(S("Player"));
    auto* bf = new QFormLayout(body);
    const struct {
        const char* label;
        double GameProject::* value;
        double lo, hi, step;
        const char* suffix;
    } rows[] = {{"Height", &GameProject::playerHeight, 0.3, 4, 0.05, " m"},   {"Eye height", &GameProject::eyeHeight, 0.2, 4, 0.05, " m"},
                {"Radius", &GameProject::radius, 0.05, 1, 0.05, " m"},        {"Walking speed", &GameProject::walkSpeed, 0, 50, 0.5, " m/s"},
                {"Running speed", &GameProject::runSpeed, 0, 100, 0.5, " m/s"}, {"Jump speed", &GameProject::jumpSpeed, 0, 30, 0.1, " m/s"},
                {"Step height", &GameProject::stepHeight, 0, 2, 0.05, " m"},  {"Steepest slope", &GameProject::maxSlope, 0, 89, 1, "°"},
                {"Field of view", &GameProject::fov, 20, 120, 1, "°"},        {"Mouse speed", &GameProject::sensitivity, 0.1, 5, 0.1, "×"}};
    for (const auto& r : rows) {
        auto* s = new QDoubleSpinBox;
        s->setRange(r.lo, r.hi), s->setSingleStep(r.step), s->setDecimals(2), s->setSuffix(S(r.suffix));
        connect(s, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
        bf->addRow(S(r.label), s);
        body_.append({s, r.value});
    }
    right->addWidget(body);
    right->addStretch();
    split->addWidget(scroll);

    auto* bottom = new QWidget;
    auto* bl = new QVBoxLayout(bottom);
    auto* bar = new QHBoxLayout;
    auto* playButton = new QPushButton(S("Play"));
    auto* buildButton = new QPushButton(S("Build Game…"));
    for (QPushButton* b : {playButton, buildButton}) b->setMinimumSize(140, 34), bar->addWidget(b);
    connect(playButton, &QPushButton::clicked, this, [this] { play(); });
    connect(buildButton, &QPushButton::clicked, this, [this] { buildDialog(); });
    bar->addStretch();
    bl->addLayout(bar);
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(2000);
    log_->setPlaceholderText(S("What the game and its scripts say shows here."));
    bl->addWidget(log_);
    split->addWidget(bottom);
    split->setSizes({560, 180});
    return split;
}

void CompanionWindow::say(const QString& text) { log_->appendPlainText(text); }

void CompanionWindow::show(const GameProject& p) {
    project_ = p;
    filling_ = true;
    name_->setText(p.name), version_->setText(p.version), author_->setText(p.author);
    ui_->setText(p.uiFolder), page_->setText(p.uiPage), sounds_->setText(p.soundFolder), icon_->setText(p.icon);
    width_->setValue(p.width), height_->setValue(p.height), fullscreen_->setChecked(p.fullscreen), menuFirst_->setChecked(p.menuFirst);
    quality_->setCurrentIndex(std::max(0, quality_->findData(p.quality)));
    for (const auto& [box, value] : body_) box->setValue(p.*value);
    filling_ = false;
    fillLevels();
    dirty_ = false, open_ = true;
    pages_->setCurrentIndex(1);
    const QPixmap pm(p.icon);
    iconView_->setPixmap(pm.isNull() ? QPixmap() : pm.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    retitle();
}

void CompanionWindow::fillLevels() {
    const bool was = std::exchange(filling_, true);
    levels_->setRowCount(int(project_.levels.size()));
    start_->clear();
    for (int i = 0; i < project_.levels.size(); ++i) {
        const GameLevel& l = project_.levels[i];
        const QString shown = project_.folder().isEmpty() ? l.file : QDir(project_.folder()).relativeFilePath(l.file);
        const QString cells[] = {l.name, l.title, shown};
        for (int c = 0; c < 3; ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c == 2) item->setFlags(item->flags() & ~Qt::ItemIsEditable), item->setToolTip(l.file);
            if (c == 2 && !QFileInfo(l.file).isFile()) item->setForeground(Qt::red);
            levels_->setItem(i, c, item);
        }
        start_->addItem(l.name);
    }
    start_->setCurrentText(project_.start.isEmpty() && !project_.levels.isEmpty() ? project_.levels.front().name : project_.start);
    filling_ = was;
}

void CompanionWindow::take() {
    project_.name = name_->text().trimmed(), project_.version = version_->text().trimmed(), project_.author = author_->text().trimmed();
    auto path = [](QLineEdit* e) { return e->text().trimmed().isEmpty() ? QString() : QDir::cleanPath(e->text().trimmed()); };
    project_.uiFolder = path(ui_), project_.uiPage = page_->text().trimmed(), project_.soundFolder = path(sounds_);
    if (const QString i = path(icon_); i != project_.icon) {
        project_.icon = i;
        const QPixmap pm(i);
        iconView_->setPixmap(pm.isNull() ? QPixmap() : pm.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    project_.width = width_->value(), project_.height = height_->value();
    project_.fullscreen = fullscreen_->isChecked(), project_.menuFirst = menuFirst_->isChecked();
    project_.quality = quality_->currentData().toString();
    for (const auto& [box, value] : body_) project_.*value = box->value();
}

void CompanionWindow::touched() {
    if (filling_) return;
    take();
    dirty_ = true;
    retitle();
}

void CompanionWindow::retitle() {
    for (QAction* a : needProject_) a->setEnabled(open_);
    setWindowModified(dirty_);
    setWindowTitle(open_ ? project_.name + S("[*] — Game Creator Companion") : S("Game Creator Companion"));
}

void CompanionWindow::remember(const QString& file) {
    QSettings s;
    QStringList list = s.value(S("companion/recent")).toStringList();
    list.removeAll(file);
    list.prepend(file);
    s.setValue(S("companion/recent"), list.mid(0, 5));
}

bool CompanionWindow::open(const QString& path) {
    if (!keep()) return false;
    GameProject p;
    QString error;
    if (!p.load(path, &error)) return QMessageBox::warning(this, S("Open Game"), error), false;
    show(p);
    remember(p.file);
    addLevels(std::exchange(offered_, {}));
    return true;
}

void CompanionWindow::openDialog() {
    const QString f = QFileDialog::getOpenFileName(this, S("Open Game"), project_.folder(), S("Games (*.formagame)"));
    if (!f.isEmpty()) open(f);
}

void CompanionWindow::newProject() {
    if (!keep()) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, S("New Game"), S("What is the game called?"), QLineEdit::Normal, S("My Game"), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    const QString where = QFileDialog::getExistingDirectory(this, S("Where its folder goes"), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    if (where.isEmpty()) return;
    GameProject p;
    QString error;
    if (!GameProject::create(QDir(where).filePath(GameProject::idFrom(name)), name, p, &error)) return void(QMessageBox::warning(this, S("New Game"), error));
    show(p);
    remember(p.file);
    addLevels(std::exchange(offered_, {}));
}

bool CompanionWindow::save() {
    if (!open_) return false;
    take();
    QString file = project_.file, error;
    if (file.isEmpty()) file = QFileDialog::getSaveFileName(this, S("Save Game"), QString(), S("Games (*.formagame)"));
    if (file.isEmpty()) return false;
    if (!project_.save(file, &error)) return QMessageBox::warning(this, S("Save Game"), error), false;
    dirty_ = false;
    retitle();
    return true;
}

bool CompanionWindow::keep() {
    if (!open_ || !dirty_) return true;
    const auto a = QMessageBox::question(this, S("Game Creator Companion"), S("Save the changes to \"%1\"?").arg(project_.name), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    return a == QMessageBox::Discard || (a == QMessageBox::Save && save());
}

void CompanionWindow::closeEvent(QCloseEvent* e) { e->setAccepted(keep()); }

void CompanionWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void CompanionWindow::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls()) {
        const QString f = u.toLocalFile();
        if (f.endsWith(S(".formagame"))) return void(open(f));
        if (isLevel(f)) files << f;
    }
    addLevels(files);
}

void CompanionWindow::offerLevel(const QString& file) {
    if (open_) addLevels({file});
    else offered_ = {file};
}

void CompanionWindow::addLevels(const QStringList& files) {
    if (!open_) return void(offered_ += files);
    bool any = false;
    for (const QString& f : files) {
        const QString path = QFileInfo(f).absoluteFilePath();
        if (!isLevel(path) || std::any_of(project_.levels.begin(), project_.levels.end(), [&](const GameLevel& l) { return l.file == path; })) continue;
        project_.levels.append({GameProject::nameForLevel(path, project_.levels), QString(), path});
        any = true;
    }
    if (any) fillLevels(), touched();
}

bool CompanionWindow::work(const QString& title, const std::function<bool(PackJob&, QString*)>& f) {
    QProgressDialog dlg(title, S("Stop"), 0, 0, this);
    dlg.setWindowTitle(title);
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(0);
    dlg.setMinimumWidth(420);
    PackJob job;
    job.say = [&dlg](const QString& s) { QMetaObject::invokeMethod(&dlg, [&dlg, s] { dlg.setLabelText(s); }, Qt::QueuedConnection); };
    job.password = [this](const QString& level) {
        QString p;
        QMetaObject::invokeMethod(this, [&] { p = QInputDialog::getText(this, S("Password"), S("The password of %1:").arg(QFileInfo(level).fileName()), QLineEdit::Password); }, Qt::BlockingQueuedConnection);
        return p;
    };
    connect(&dlg, &QProgressDialog::canceled, this, [&job] { job.cancel = true; });
    bool ok = false;
    QString error;
    QEventLoop loop;
    std::unique_ptr<QThread> t(QThread::create([&] {
        try {
            ok = f(job, &error);
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
    }));
    connect(t.get(), &QThread::finished, &loop, &QEventLoop::quit);
    dlg.show();
    t->start();
    loop.exec();
    t->wait();
    dlg.disconnect(this);
    dlg.close();
    for (const QString& n : job.notes) say(n);
    if (!ok) {
        say(error);
        if (!job.cancel) QMessageBox::warning(this, title, error);
    }
    return ok;
}

bool CompanionWindow::play() {
    if (!open_) return false;
    take();
    if (game_) game_->disconnect(this), game_->kill(), game_->waitForFinished(2000), game_->deleteLater(), game_ = nullptr;
#ifdef _WIN32
    const QString player = playerFor(GameTarget::Windows);
#else
    const QString player = playerFor(GameTarget::Linux);
#endif
    if (player.isEmpty()) return QMessageBox::warning(this, S("Play"), S("The game player is not installed beside the Game Creator Companion.")), false;
    const QString pack = temp_.filePath(S("play.pack"));
    const GameProject p = project_;
    log_->clear();
    if (!work(S("Play"), [&](PackJob& job, QString* error) { return makePack(p, pack, job, error); })) return false;
    game_ = new QProcess(this);
    game_->setProcessChannelMode(QProcess::MergedChannels);
    connect(game_, &QProcess::readyRead, this, [this] {
        const QString text = QString::fromUtf8(game_->readAll()).trimmed();
        if (!text.isEmpty()) say(text);
    });
    connect(game_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) say(S("The game could not start: %1").arg(game_->errorString()));
    });
    connect(game_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus s) { say(s == QProcess::NormalExit && code == 0 ? S("The game ended.") : S("The game stopped with an error.")); });
    game_->start(player, {S("--pack"), pack, S("--dev")});
    say(S("Playing \"%1\"…").arg(p.name));
    return true;
}

void CompanionWindow::buildDialog() {
    if (!open_) return;
    take();
    if (const QString why = project_.problem(); !why.isEmpty()) return void(QMessageBox::warning(this, S("Build Game"), why));
    QDialog d(this);
    d.setWindowTitle(S("Build Game"));
    auto* l = new QVBoxLayout(&d);
    auto* win = new QCheckBox(S("Windows (.exe)"));
    auto* lin = new QCheckBox(S("Linux (.AppImage)"));
    QSettings s;
    for (auto [box, t, key] : {std::tuple{win, GameTarget::Windows, "companion/windows"}, std::tuple{lin, GameTarget::Linux, "companion/linux"}}) {
        const bool have = !playerFor(t).isEmpty();
        box->setEnabled(have);
        box->setChecked(have && s.value(S(key), true).toBool());
        l->addWidget(box);
    }
    auto* note = new QLabel(S("Each is one file with the whole game inside, for 64-bit computers with OpenGL 3.3. The program that runs it (Forma's game player, with Animus and Raccoon) is free "
                              "software under the GNU AGPL 3 or later: its licence, and where to find its source, are packed with the game (run it with --licenses). "
                              "Your levels, pages and sounds stay yours."));
    note->setWordWrap(true);
    l->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* go = buttons->addButton(S("Build…"), QDialogButtonBox::AcceptRole);
    auto check = [=] { go->setEnabled(win->isChecked() || lin->isChecked()); };
    connect(win, &QCheckBox::toggled, &d, check), connect(lin, &QCheckBox::toggled, &d, check), check();
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept), connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    l->addWidget(buttons);
    d.setMinimumWidth(460);
    if (d.exec() != QDialog::Accepted) return;
    if (win->isEnabled()) s.setValue(S("companion/windows"), win->isChecked());
    if (lin->isEnabled()) s.setValue(S("companion/linux"), lin->isChecked());
    const QString to = QFileDialog::getExistingDirectory(this, S("Where the Game Goes"), s.value(S("companion/out"), project_.folder()).toString());
    if (to.isEmpty()) return;
    s.setValue(S("companion/out"), to);
    QStringList there;
    for (auto [box, t] : {std::pair{win, GameTarget::Windows}, std::pair{lin, GameTarget::Linux}})
        if (box->isChecked() && QFileInfo::exists(QDir(to).filePath(gameFileName(project_, t)))) there << gameFileName(project_, t);
    if (!there.isEmpty() && QMessageBox::question(this, S("Build Game"), S("Replace %1 in %2?").arg(there.join(S(" and ")), to)) != QMessageBox::Yes) return;
    if (build(to, win->isChecked(), lin->isChecked()) && QMessageBox::information(this, S("Build Game"), S("The game is ready in %1.").arg(to), QMessageBox::Open | QMessageBox::Ok) == QMessageBox::Open)
        QDesktopServices::openUrl(QUrl::fromLocalFile(to));
}

bool CompanionWindow::build(const QString& folder, bool windows, bool linux_) {
    take();
    const GameProject p = project_;
    log_->clear();
    QStringList made;
    const bool ok = work(S("Build Game"), [&](PackJob& job, QString* error) {
        QTemporaryDir dir;
        const QString pack = dir.filePath(S("game.pack"));
        if (!makePack(p, pack, job, error)) return false;
        for (const GameTarget t : {GameTarget::Windows, GameTarget::Linux}) {
            if (!(t == GameTarget::Windows ? windows : linux_)) continue;
            const QString file = QDir(folder).filePath(gameFileName(p, t));
            job.say(S("Writing %1…").arg(QFileInfo(file).fileName()));
            if (!exportGame(p, t, pack, file, error)) return false;
            made << file;
        }
        return true;
    });
    for (const QString& f : made) say(S("Made %1 (%2 MB)").arg(f).arg(double(QFileInfo(f).size()) / 1e6, 0, 'f', 1));
    return ok;
}

} // namespace forma
