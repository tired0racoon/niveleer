// SPDX-License-Identifier: MIT
#include "command_search.h"

#include "theme.h"
#include "interface_icons.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCompleter>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QKeyEvent>
#include <QListView>
#include <QPainter>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QXmlStreamReader>

#include <algorithm>

namespace modeler::app {

namespace {

constexpr int kGroupRole = Qt::UserRole + 1;
constexpr int kShortcutRole = Qt::UserRole + 2;
constexpr int kRowRole = Qt::UserRole + 3;  // index into shown_, -1 for the "nothing found" row

// Lower case, without mnemonics, trailing dots and shortcut hints in brackets.
QString clean(QString s) {
    s.replace("&&", "\x01");
    s.remove('&');
    s.replace("\x01", "&");
    s = s.trimmed();
    while (s.endsWith("...")) s.chop(3);
    if (s.endsWith(QChar(0x2026))) s.chop(1);
    return s.trimmed().toLower();
}

// Each text of the translations with its counterparts in the other
// language (source <-> translation), read from the bundled .ts files of
// every language, so that a command is found in either language.
const QHash<QString, QStringList>& lexicon() {
    static const QHash<QString, QStringList> map = [] {
        QHash<QString, QStringList> m;
        const QDir dir(":/i18n");
        for (const QString& name : dir.entryList({"*.ts"}, QDir::Files)) {
            QFile f(dir.filePath(name));
            if (!f.open(QIODevice::ReadOnly)) continue;
            QXmlStreamReader xml(&f);
            QString source, translation;
            bool unfinished = false;
            while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isStartElement()) {
                    if (xml.name() == QLatin1String("message")) {
                        source.clear();
                        translation.clear();
                        unfinished = false;
                    } else if (xml.name() == QLatin1String("source")) {
                        source = xml.readElementText();
                    } else if (xml.name() == QLatin1String("translation")) {
                        unfinished = xml.attributes().value(QLatin1String("type")) == QLatin1String("unfinished");
                        translation = xml.readElementText();
                    }
                } else if (xml.isEndElement() && xml.name() == QLatin1String("message")) {
                    if (unfinished || translation.isEmpty() || source.size() > 200) continue;
                    const QString s = clean(source), t = clean(translation);
                    if (s.isEmpty() || t.isEmpty() || s == t) continue;
                    if (!m[s].contains(t)) m[s] << t;
                    if (!m[t].contains(s)) m[t] << s;
                }
            }
        }
        return m;
    }();
    return map;
}

bool isWordStart(const QString& h, qsizetype i) { return i == 0 || !h.at(i - 1).isLetterOrNumber(); }

// How well one word of the query fits one text: 0 when it does not.
double tokenScore(const QString& t, const QString& h, bool gaps = true) {
    if (t.isEmpty() || h.isEmpty()) return 0;
    if (h.startsWith(t)) return 100;
    for (qsizetype i = h.indexOf(t); i >= 0; i = h.indexOf(t, i + 1))
        if (isWordStart(h, i)) return 85;
    if (h.contains(t)) return 60;
    if (!gaps || t.size() < 3) return 0;
    // Letters in order with gaps ("filet" in "fillet", "extr" in "extrude"):
    // better the closer together they are and the earlier they start.
    qsizetype first = -1, pos = 0;
    for (const QChar c : t) {
        const qsizetype i = h.indexOf(c, pos);
        if (i < 0) return 0;
        if (first < 0) first = i;
        pos = i + 1;
    }
    const double span = double(pos - first);
    return 45.0 * double(t.size()) / span - std::min<double>(double(first), 10.0);
}

class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize s = QStyledItemDelegate::sizeHint(option, index);
        s.setHeight(std::max(s.height(), 30));
        return s;
    }
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const bool selected = opt.state & QStyle::State_Selected;
        p->save();
        if (selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(theme::color(theme::Role::AccentSoft));
            p->drawRoundedRect(QRectF(opt.rect).adjusted(2, 1, -2, -1), 4, 4);
        }
        const QRect r = opt.rect.adjusted(8, 0, -10, 0);
        int x = r.left();
        if (!opt.icon.isNull()) {
            opt.icon.paint(p, QRect(x, r.center().y() - 10, 20, 20));
            x += 28;
        }
        const QString name = index.data(Qt::DisplayRole).toString();
        const QString group = index.data(kGroupRole).toString();
        const QString keys = index.data(kShortcutRole).toString();
        QFont nameFont = opt.font;
        const bool placeholder = index.data(kRowRole).toInt() < 0;
        p->setFont(nameFont);
        QFontMetrics fm(nameFont);
        int right = r.right();
        if (!keys.isEmpty()) {
            const int w = fm.horizontalAdvance(keys);
            p->setPen(theme::color(theme::Role::Muted));
            p->drawText(QRect(right - w, r.top(), w, r.height()), Qt::AlignVCenter | Qt::AlignRight, keys);
            right -= w + 14;
        }
        p->setPen(theme::color(placeholder ? theme::Role::Muted : theme::Role::Text));
        const QString shownName = fm.elidedText(name, Qt::ElideRight, std::max(0, right - x));
        p->drawText(QRect(x, r.top(), right - x, r.height()), Qt::AlignVCenter | Qt::AlignLeft, shownName);
        x += fm.horizontalAdvance(shownName) + 10;
        if (!group.isEmpty() && x < right) {
            QFont gf = nameFont;
            gf.setPointSizeF(gf.pointSizeF() * 0.9);
            p->setFont(gf);
            p->setPen(theme::color(theme::Role::Subtle));
            p->drawText(QRect(x, r.top(), right - x, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                        QFontMetrics(gf).elidedText(group, Qt::ElideRight, right - x));
        }
        p->restore();
    }
};

}  // namespace

QStringList CommandSearch::searchTexts(const QAction* a, QStringList* tips) {
    QStringList names, tipTexts;
    const auto& lx = lexicon();
    auto add = [&](QStringList& out, const QString& s, bool other) {
        const QString c = clean(s);
        if (c.isEmpty()) return;
        if (!out.contains(c)) out << c;
        if (other)
            for (const QString& o : lx.value(c))
                if (!out.contains(o)) out << o;
    };
    add(names, a->text(), true);
    add(names, a->iconText(), true);
    add(names, a->property("englishText").toString(), true);
    QString key = a->objectName();
    if (const qsizetype colon = key.indexOf(':'); colon >= 0) key = key.mid(colon + 1);
    key.replace('_', ' ').replace('-', ' ');
    add(names, key, false);
    add(tipTexts, a->statusTip(), true);
    QString tip = a->toolTip();
    if (const qsizetype bracket = tip.lastIndexOf(" ("); bracket > 0 && tip.endsWith(')')) tip.truncate(bracket);
    add(tipTexts, tip, true);
    if (tips) *tips = tipTexts;
    else names << tipTexts;
    return names;
}

CommandSearch::CommandSearch(Source source, QWidget* parent) : QLineEdit(parent), source_(std::move(source)) {
    setObjectName("commandSearch");
    setClearButtonEnabled(true);
    addAction(uiIcon("search"), QLineEdit::LeadingPosition);
    setPlaceholderText(tr("Search commands (Ctrl+K)"));
    setToolTip(tr("Find a command by name, in English or Russian, and run it on the selection (Ctrl+K)"));
    setFixedWidth(240);
    theme::style(this, "QLineEdit#commandSearch { border: 1px solid {border}; border-radius: 11px; padding: 2px 6px; "
                       "background: {base}; } QLineEdit#commandSearch:focus { border-color: {accent}; }");

    model_ = new QStandardItemModel(this);
    completer_ = new QCompleter(model_, this);
    completer_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    completer_->setCaseSensitivity(Qt::CaseInsensitive);
    completer_->setMaxVisibleItems(12);
    completer_->setWidget(this);
    auto* view = new QListView;
    view->setUniformItemSizes(true);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    completer_->setPopup(view);
    view->setItemDelegate(new RowDelegate(view));
    theme::style(view, "QListView { border: 1px solid {border}; background: {base}; padding: 2px; }");

    connect(this, &QLineEdit::textEdited, this, &CommandSearch::updateList);
    connect(completer_, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this](const QModelIndex& index) {
        const int row = index.data(kRowRole).toInt();
        QAction* a = row >= 0 && row < static_cast<int>(shown_.size()) ? shown_[row].data() : nullptr;
        // After the list has closed: a command may open a dialog.
        QTimer::singleShot(0, this, [this, a = QPointer<QAction>(a)] {
            if (a) run(a);
            else leave();
        });
    });
}

std::vector<CommandSearch::Entry> CommandSearch::find(const QString& query) const {
    const QStringList tokens = clean(query).split(' ', Qt::SkipEmptyParts);
    std::vector<Entry> out;
    if (tokens.isEmpty() || !source_) return out;
    struct Scored {
        Entry e;
        double score;
        QString name;
    };
    std::vector<Scored> scored;
    for (const Entry& e : source_()) {
        QAction* a = e.action;
        if (!a || !a->isEnabled() || !a->isVisible() || a->isSeparator() || clean(a->text()).isEmpty()) continue;
        if (std::any_of(scored.begin(), scored.end(), [&](const Scored& s) { return s.e.action == a; })) continue;
        QStringList tips;
        const QStringList names = searchTexts(a, &tips);
        const QString group = clean(e.group);
        double total = 0;
        bool all = true;
        for (const QString& t : tokens) {
            // The names count fully, the words of the tips and the group less
            // (and only as written: letters with gaps match almost any sentence).
            double best = 0;
            for (const QString& n : names) best = std::max(best, tokenScore(t, n));
            for (const QString& tip : tips) best = std::max(best, tokenScore(t, tip, false) * 0.55);
            best = std::max(best, tokenScore(t, group, false) * 0.4);
            if (best <= 0) {
                all = false;
                break;
            }
            total += best;
        }
        if (all) scored.push_back({e, total, clean(a->text())});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored& x, const Scored& y) {
        if (x.score != y.score) return x.score > y.score;
        if (x.name.size() != y.name.size()) return x.name.size() < y.name.size();
        return x.name < y.name;
    });
    for (auto& s : scored) out.push_back(s.e);
    return out;
}

void CommandSearch::updateList() {
    model_->clear();
    shown_.clear();
    const QString q = text().trimmed();
    if (q.isEmpty()) {
        completer_->popup()->hide();
        return;
    }
    const auto found = find(q);
    for (const Entry& e : found) {
        if (shown_.size() >= 40) break;
        auto* item = new QStandardItem(e.action->icon(), clean(e.action->text()).isEmpty()
                                                             ? QString()
                                                             : QString(e.action->text()).remove('&').remove("..."));
        item->setData(e.group, kGroupRole);
        item->setData(e.action->shortcut().toString(QKeySequence::NativeText), kShortcutRole);
        item->setData(static_cast<int>(shown_.size()), kRowRole);
        item->setToolTip(e.action->statusTip());
        model_->appendRow(item);
        shown_.emplace_back(e.action);
    }
    if (found.empty()) {
        auto* item = new QStandardItem(tr("No command matches \"%1\"").arg(q));
        item->setData(-1, kRowRole);
        item->setFlags(Qt::ItemIsEnabled);
        model_->appendRow(item);
    }
    const int w = std::max(width(), 430);
    completer_->complete(QRect(width() - w, 0, w, height()));
    if (!found.empty()) completer_->popup()->setCurrentIndex(model_->index(0, 0));
}

void CommandSearch::activate() {
    setFocus(Qt::ShortcutFocusReason);
    selectAll();
    if (!text().trimmed().isEmpty()) updateList();
}

void CommandSearch::setQuery(const QString& query) {
    setText(query);
    updateList();
}

QAbstractItemView* CommandSearch::popup() const { return completer_->popup(); }

QAction* CommandSearch::currentAction() const {
    int row = 0;
    if (popup()->isVisible() && popup()->currentIndex().isValid()) row = popup()->currentIndex().data(kRowRole).toInt();
    if (shown_.empty() && !text().trimmed().isEmpty()) {
        const auto found = find(text());
        return found.empty() ? nullptr : found.front().action;
    }
    return row >= 0 && row < static_cast<int>(shown_.size()) ? shown_[row].data() : nullptr;
}

bool CommandSearch::runCurrent() {
    QAction* a = currentAction();
    if (!a) return false;
    run(a);
    return true;
}

void CommandSearch::run(QAction* a) {
    leave();
    if (!a->isEnabled()) return;
    emit commandRun(a);
    a->trigger();
}

void CommandSearch::leave() {
    completer_->popup()->hide();
    clear();
    model_->clear();
    shown_.clear();
    // Back to the view, so the keys of the command work at once.
    if (QWidget* w = window()) {
        if (QWidget* c = w->findChild<QWidget*>("viewport")) c->setFocus(Qt::OtherFocusReason);
        else w->setFocus(Qt::OtherFocusReason);
    }
}

bool CommandSearch::event(QEvent* e) {
    // Plain keys belong to the field while it has the focus, not to the
    // single-key shortcuts of the window (E, K, Enter, Esc...).
    if (e->type() == QEvent::ShortcutOverride) {
        auto* ke = static_cast<QKeyEvent*>(e);
        if (!(ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            e->accept();
            return true;
        }
    }
    return QLineEdit::event(e);
}

void CommandSearch::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (!runCurrent() && text().trimmed().isEmpty()) leave();
            return;
        case Qt::Key_Escape: leave(); return;
        case Qt::Key_Down:
            if (!popup()->isVisible() && !text().trimmed().isEmpty()) updateList();
            return;
        default: QLineEdit::keyPressEvent(e);
    }
}

}  // namespace modeler::app
