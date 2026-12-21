// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - interface languages (see I18n.h).
#include "I18n.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QGroupBox>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLibraryInfo>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTranslator>
#include <QTreeWidget>

#include <vector>

namespace forma::i18n {

namespace {

struct Pattern {
    QRegularExpression re;
    std::vector<int> places; // the %n each group fills
    QString to;
    QString anchor;         // its longest literal piece: a text without it cannot match
};

struct Catalog {
    QString code;
    QHash<QString, QString> exact;
    QHash<QString, QString> bare;   // keys without their & (menu mnemonics)
    std::vector<Pattern> patterns;
    QHash<QString, QString> cache;
};

Catalog& catalog() {
    static Catalog c;
    return c;
}

// FORMA_I18N_DUMP=<file>: every text shown is written there when Forma ends (for translators: what to translate).
struct Dump {
    QString path;
    QSet<QString> seen;
    ~Dump() {
        if (path.isEmpty()) return;
        QStringList l(seen.begin(), seen.end());
        l.sort();
        QJsonObject o;
        for (const QString& s : l) o.insert(s, QString());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(o).toJson());
    }
};
Dump& dump() {
    static Dump d;
    return d;
}
bool active() { return !catalog().exact.isEmpty() || !dump().path.isEmpty(); }

QString withoutMnemonic(const QString& s) {
    if (!s.contains(QLatin1Char('&'))) return s;
    QString o;
    o.reserve(s.size());
    for (int i = 0; i < s.size(); ++i) {
        if (s[i] == QLatin1Char('&')) {
            if (i + 1 < s.size() && s[i + 1] == QLatin1Char('&')) o += s[++i];
            continue;
        }
        o += s[i];
    }
    return o;
}

void addPattern(Catalog& c, const QString& from, const QString& to) {
    static const QRegularExpression slot(QStringLiteral("%(\\d)"));
    Pattern p;
    QString re;
    QString longest;
    int at = 0;
    auto it = slot.globalMatch(from);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString lit = from.mid(at, m.capturedStart() - at);
        if (lit.size() > longest.size()) longest = lit;
        re += QRegularExpression::escape(lit) + QStringLiteral("(.+?)");
        p.places.push_back(m.captured(1).toInt());
        at = m.capturedEnd();
    }
    const QString tail = from.mid(at);
    if (tail.size() > longest.size()) longest = tail;
    re += QRegularExpression::escape(tail);
    if (p.places.empty() || longest.trimmed().size() < 2) return; // ("%1 %2": would match anything)
    p.re = QRegularExpression(QRegularExpression::anchoredPattern(re), QRegularExpression::DotMatchesEverythingOption);
    p.to = to;
    p.anchor = longest;
    c.patterns.push_back(std::move(p));
}

bool load(Catalog& c, const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QString from = it.key(), to = it.value().toString();
        if (from.startsWith(QLatin1Char('_')) || to.isEmpty()) continue; // (_meta; not translated yet)
        c.exact.insert(from, to);
        const QString b = withoutMnemonic(from);
        if (b != from && !c.bare.contains(b)) c.bare.insert(b, to);
    }
    return !o.isEmpty();
}

QString lookup(const QString& s, int depth);

// One line: exact, without its mnemonic, then the patterns.
QString lookupLine(const QString& s, int depth) {
    Catalog& c = catalog();
    if (auto it = c.exact.constFind(s); it != c.exact.constEnd()) return *it;
    if (s.contains(QLatin1Char('&'))) {
        const QString b = withoutMnemonic(s);
        if (auto it = c.exact.constFind(b); it != c.exact.constEnd()) return *it;
        if (auto it = c.bare.constFind(b); it != c.bare.constEnd()) return *it;
    } else if (auto it = c.bare.constFind(s); it != c.bare.constEnd()) {
        return withoutMnemonic(*it);
    }
    // "Cut (Ctrl+X)", "Triangle (V)": the name translated, the keys as they are
    static const QRegularExpression keys(QStringLiteral("^(.+?)( \\((?:[A-Z][A-Za-z0-9]*\\+)*[A-Za-z0-9]{1,6}(?:,? (?:or )?(?:[A-Z][A-Za-z0-9]*\\+)*[A-Za-z0-9]{1,6})*\\))$"));
    if (depth < 2)
        if (const auto m = keys.match(s); m.hasMatch()) {
            const QString head = m.captured(1);
            const QString t = lookupLine(head, depth + 1);
            if (t != head) return t + m.captured(2);
        }
    // (spaces round it kept: " mm" suffixes and the like)
    const QString t = s.trimmed();
    if (!t.isEmpty() && t.size() != s.size()) {
        if (auto it = c.exact.constFind(t); it != c.exact.constEnd()) return s.left(s.indexOf(t)) + *it + s.mid(s.indexOf(t) + t.size());
    }
    if (depth < 2)
        for (const Pattern& p : c.patterns) {
            if (!s.contains(p.anchor)) continue;
            const auto m = p.re.match(s);
            if (!m.hasMatch()) continue;
            QString out = p.to;
            // (from the highest %n down: %1 does not eat %10's start)
            std::vector<std::pair<int, QString>> fill;
            for (size_t g = 0; g < p.places.size(); ++g) fill.push_back({p.places[g], lookup(m.captured(int(g) + 1), depth + 1)});
            std::sort(fill.begin(), fill.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& [n, v] : fill) out.replace(QStringLiteral("%") + QString::number(n), v);
            return out;
        }
    return s;
}

QString lookup(const QString& s, int depth) {
    if (s.isEmpty()) return s;
    const QString one = lookupLine(s, depth);
    // Rich text ("<b>Part</b>", "<b>Cog</b> stays put"): the words between the tags, each piece by itself.
    if (one == s && s.contains(QLatin1Char('<')) && s.contains(QLatin1Char('>')) && depth < 2) {
        static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
        QString out;
        int at = 0;
        bool any = false;
        auto piece = [&](const QString& text) {
            const QString t = text.trimmed();
            if (t.isEmpty()) {
                out += text;
                return;
            }
            const QString tr = lookup(t, depth + 1);
            any |= tr != t;
            const int i = text.indexOf(t);
            out += text.left(i) + tr + text.mid(i + t.size());
        };
        auto it = tag.globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            piece(s.mid(at, m.capturedStart() - at));
            out += m.captured();
            at = m.capturedEnd();
        }
        piece(s.mid(at));
        if (any) return out;
    }
    if (one != s || !s.contains(QLatin1Char('\n'))) return one;
    // Lines one by one (notes joined into one label).
    QStringList lines = s.split(QLatin1Char('\n'));
    bool any = false;
    for (QString& l : lines) {
        const QString t = lookupLine(l, depth);
        any |= t != l;
        l = t;
    }
    return any ? lines.join(QLatin1Char('\n')) : s;
}

// ---- widgets ------------------------------------------------------------------------------------------------------

const char* kProp = "_i18n"; // field -> the text we put there (anything else there now was set by the program)
constexpr int kItemRole = Qt::UserRole + 0x7a11;

template <class Set>
void field(QObject* o, const char* name, const QString& now, Set set) {
    if (now.isEmpty()) return;
    QVariantHash h = o->property(kProp).toHash();
    const QString key = QString::fromLatin1(name);
    if (auto it = h.constFind(key); it != h.constEnd() && it->toString() == now) return;
    const QString t = tr(now);
    h.insert(key, t);
    o->setProperty(kProp, h);
    if (t != now) set(t);
}

void translateOne(QWidget* w) {
    if (!w || w->property("i18nSkip").toBool()) return;
    field(w, "windowTitle", w->windowTitle(), [w](const QString& t) { w->setWindowTitle(t); });
    field(w, "toolTip", w->toolTip(), [w](const QString& t) { w->setToolTip(t); });
    field(w, "statusTip", w->statusTip(), [w](const QString& t) { w->setStatusTip(t); });
    field(w, "whatsThis", w->whatsThis(), [w](const QString& t) { w->setWhatsThis(t); });
    if (auto* l = qobject_cast<QLabel*>(w)) field(l, "text", l->text(), [l](const QString& t) { l->setText(t); });
    else if (auto* b = qobject_cast<QAbstractButton*>(w)) field(b, "text", b->text(), [b](const QString& t) { b->setText(t); });
    else if (auto* g = qobject_cast<QGroupBox*>(w)) field(g, "title", g->title(), [g](const QString& t) { g->setTitle(t); });
    else if (auto* e = qobject_cast<QLineEdit*>(w))
        field(e, "placeholder", e->placeholderText(), [e](const QString& t) { e->setPlaceholderText(t); });
    else if (auto* c = qobject_cast<QComboBox*>(w)) {
        if (!c->isEditable())
            for (int i = 0; i < c->count(); ++i) {
                const QString now = c->itemText(i);
                if (now.isEmpty() || c->itemData(i, kItemRole).toString() == now) continue;
                const QString t = tr(now);
                c->setItemData(i, t, kItemRole);
                if (t != now) c->setItemText(i, t);
            }
    } else if (auto* tb = qobject_cast<QTabBar*>(w)) {
        for (int i = 0; i < tb->count(); ++i) {
            const QString now = tb->tabText(i);
            const QString t = tr(now);
            if (t != now) tb->setTabText(i, t);
            const QString tip = tb->tabToolTip(i), tt = tr(tip);
            if (tt != tip) tb->setTabToolTip(i, tt);
        }
    } else if (auto* tw = qobject_cast<QTreeWidget*>(w)) {
        if (QTreeWidgetItem* h = tw->headerItem())
            for (int i = 0; i < h->columnCount(); ++i) {
                const QString now = h->text(i), t = tr(now);
                if (t != now) h->setText(i, t);
            }
    }
    if (auto* s = qobject_cast<QSpinBox*>(w)) {
        field(s, "suffix", s->suffix(), [s](const QString& t) { s->setSuffix(t); });
        field(s, "prefix", s->prefix(), [s](const QString& t) { s->setPrefix(t); });
    } else if (auto* d = qobject_cast<QDoubleSpinBox*>(w)) {
        field(d, "suffix", d->suffix(), [d](const QString& t) { d->setSuffix(t); });
        field(d, "prefix", d->prefix(), [d](const QString& t) { d->setPrefix(t); });
    }
    if (auto* a = qobject_cast<QAbstractSpinBox*>(w))
        field(a, "special", a->specialValueText(), [a](const QString& t) { a->setSpecialValueText(t); });
    if (auto* m = qobject_cast<QMenu*>(w)) field(m, "title", m->title(), [m](const QString& t) { m->setTitle(t); });
    for (QAction* a : w->actions()) translate(a);
}

// Translates what is shown as it is shown: each widget once it is set up, and a window and all in it each time
// it opens (texts the program set meanwhile included).
class Filter : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* o, QEvent* e) override {
        const QEvent::Type t = e->type();
        // (texts the program changes while shown: translated just before they are drawn)
        if (t == QEvent::Paint) {
            if (o->property("i18nSkip").toBool()) return false;
            if (auto* l = qobject_cast<QLabel*>(o)) field(l, "text", l->text(), [l](const QString& s) { l->setText(s); });
            else if (auto* b = qobject_cast<QAbstractButton*>(o)) field(b, "text", b->text(), [b](const QString& s) { b->setText(s); });
            return false;
        }
        if (t == QEvent::Polish || t == QEvent::Show) {
            if (auto* w = qobject_cast<QWidget*>(o)) {
                if (t == QEvent::Show && w->isWindow()) translate(w);
                else translateOne(w);
            }
        }
        return false;
    }
};

} // namespace

const QList<Language>& languages() {
    static const QList<Language> list = {
        {QString(), QStringLiteral("System")},
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
        {QStringLiteral("ru"), QStringLiteral("Русский")},
        {QStringLiteral("de"), QStringLiteral("Deutsch")},
        {QStringLiteral("zh"), QStringLiteral("中文 (简体)")},
        {QStringLiteral("es"), QStringLiteral("Español")},
    };
    return list;
}

QString chosen() { return QSettings().value(QStringLiteral("language")).toString(); }

void choose(const QString& code) { QSettings().setValue(QStringLiteral("language"), code); }

QString current() {
    QString c = qEnvironmentVariable("FORMA_LANGUAGE", chosen());
    if (c.isEmpty()) c = QLocale::system().name().left(2).toLower();
    for (const Language& l : languages())
        if (!l.code.isEmpty() && l.code == c) return c;
    return QStringLiteral("en");
}

void install(QApplication& app, const QString& codeIn) {
    const QString code = codeIn.isEmpty() ? current() : codeIn;
    Catalog& c = catalog();
    c = Catalog();
    c.code = code;
    dump().path = qEnvironmentVariable("FORMA_I18N_DUMP");
    // (once, however often the language is installed)
    static bool filtering = false;
    auto filter = [&] {
        if (!filtering) app.installEventFilter(new Filter(&app));
        filtering = true;
    };
    if (!dump().path.isEmpty()) filter();
    static QTranslator* qt = nullptr;
    if (qt) {
        app.removeTranslator(qt);
        delete qt;
        qt = nullptr;
    }
    if (code == QLatin1String("en")) return;
    // Built in, then the translator's own copy over it.
    load(c, QStringLiteral(":/i18n/%1.json").arg(code));
    const QString own = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/i18n/%1.json").arg(code);
    if (QFile::exists(own)) load(c, own);
    for (auto it = c.exact.constBegin(); it != c.exact.constEnd(); ++it)
        if (it.key().contains(QLatin1Char('%'))) addPattern(c, it.key(), it.value());
    // Longer patterns first: the most specific wins.
    std::stable_sort(c.patterns.begin(), c.patterns.end(),
                     [](const Pattern& a, const Pattern& b) { return a.re.pattern().size() > b.re.pattern().size(); });
    // Qt's own texts (standard buttons, file dialogs), where Qt's translations are installed.
    qt = new QTranslator(&app);
    for (const QString& dir : {QLibraryInfo::path(QLibraryInfo::TranslationsPath),
                               QApplication::applicationDirPath() + QStringLiteral("/translations"),
                               QApplication::applicationDirPath() + QStringLiteral("/../share/qt6/translations")})
        if (qt->load(QStringLiteral("qtbase_") + code, dir)) {
            app.installTranslator(qt);
            break;
        }
    if (qt->isEmpty()) {
        delete qt;
        qt = nullptr;
    }
    filter();
    // (numbers keep the locale they had: typed and saved values read the same in every language)
}

QString tr(const QString& english) {
    Catalog& c = catalog();
    if (english.isEmpty()) return english;
    if (!dump().path.isEmpty()) dump().seen.insert(english);
    if (c.exact.isEmpty()) return english;
    if (auto it = c.cache.constFind(english); it != c.cache.constEnd()) return *it;
    const QString t = lookup(english, 0);
    if (c.cache.size() > 50000) c.cache.clear();
    c.cache.insert(english, t);
    return t;
}

void translate(QAction* a) {
    if (!a || !active() || a->isSeparator()) return;
    field(a, "text", a->text(), [a](const QString& t) { a->setText(t); });
    // (a tooltip of its own: else it follows the text)
    if (a->toolTip() != withoutMnemonic(a->text()))
        field(a, "toolTip", a->toolTip(), [a](const QString& t) { a->setToolTip(t); });
    field(a, "statusTip", a->statusTip(), [a](const QString& t) { a->setStatusTip(t); });
    field(a, "whatsThis", a->whatsThis(), [a](const QString& t) { a->setWhatsThis(t); });
    if (QMenu* m = a->menu()) translateOne(m);
}

void translate(QWidget* w) {
    if (!w || !active()) return;
    translateOne(w);
    for (QWidget* c : w->findChildren<QWidget*>()) translateOne(c);
    for (QAction* a : w->findChildren<QAction*>()) translate(a);
}

int catalogSize() { return int(catalog().exact.size()); }

} // namespace forma::i18n
