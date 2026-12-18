#include "keymap.h"

#include <QKeyEvent>
#include <utility>
#include <vector>

namespace keymap {

namespace {

// Every command has a key on a function key layer where one fits, so
// the bar shows it while the modifier is held. One rule per layer:
//   plain  FAR's row.
//   Shift  the same verb as the plain key, another form. F9 and F10 are
//          the stated exception: the menu and quit have no other form,
//          so their slots hold undo and redo.
//   Ctrl   what is shown, toggles only: F1 to F4 the parts of the
//          window, F5 to F10 the settings of the tab.
//   Ctrl+Shift  what the three above had no room for: going places
//          first (F1 back, F2 forward, F3 the panes swapped, F4 the
//          other pane brought here); under F5, copy, the path and
//          beside it the name as text; under F8, where trash and
//          delete are, the trash itself (F7 restore, F8 empty); F9
//          and F10 move the tab along its strip.
//   Alt    tools and panels that open something or go somewhere, then
//          the marks as one block (F8 to F10). Alt+F4 stays empty:
//          window managers take it.
// Letter chords and the keys other file managers use come second.
std::vector<std::pair<QKeySequence, Command>>& table()
{
    static std::vector<std::pair<QKeySequence, Command>> t = {
        {QKeySequence(Qt::Key_F1), Command::Help},
        {QKeySequence(Qt::Key_F2), Command::Rename},
        {QKeySequence(Qt::Key_F3), Command::View},
        {QKeySequence(Qt::Key_F4), Command::Edit},
        {QKeySequence(Qt::Key_F5), Command::Copy},
        {QKeySequence(Qt::Key_F6), Command::Move},
        {QKeySequence(Qt::Key_F7), Command::Mkdir},
        {QKeySequence(Qt::Key_F8), Command::Trash},
        {QKeySequence(Qt::Key_F9), Command::Menu},
        {QKeySequence(Qt::Key_F10), Command::Quit},
        {QKeySequence(Qt::SHIFT | Qt::Key_F1), Command::About},
        {QKeySequence(Qt::SHIFT | Qt::Key_F4), Command::NewFile},
        {QKeySequence(Qt::SHIFT | Qt::Key_F8), Command::DeletePermanent},
        {QKeySequence(Qt::ALT | Qt::Key_F7), Command::Find},
        {QKeySequence(Qt::CTRL | Qt::Key_F1), Command::HideLeft},
        {QKeySequence(Qt::CTRL | Qt::Key_F2), Command::HideRight},
        {QKeySequence(Qt::CTRL | Qt::Key_F5), Command::ToggleSizes},
        {QKeySequence(Qt::Key_Tab), Command::SwitchPane},
        {QKeySequence(Qt::SHIFT | Qt::Key_Tab), Command::FocusTree},
        {QKeySequence(Qt::CTRL | Qt::Key_T), Command::NewTab},
        {QKeySequence(Qt::CTRL | Qt::Key_W), Command::CloseTab},
        {QKeySequence(Qt::CTRL | Qt::Key_Tab), Command::NextTab},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), Command::PrevTab},
        {QKeySequence(Qt::CTRL | Qt::Key_F7), Command::ToggleHidden},
        {QKeySequence(Qt::CTRL | Qt::Key_H), Command::ToggleHidden},
        {QKeySequence(Qt::CTRL | Qt::Key_R), Command::Reload},
        {QKeySequence(Qt::Key_Insert), Command::Mark},
        {QKeySequence(Qt::SHIFT | Qt::Key_Down), Command::Mark},  // keyboards without Insert
        {QKeySequence(Qt::SHIFT | Qt::Key_Up), Command::MarkUp},
        {QKeySequence(Qt::Key_Space), Command::MarkToggle},
        {QKeySequence(Qt::CTRL | Qt::Key_A), Command::MarkAll},
        {QKeySequence(Qt::ALT | Qt::Key_F8), Command::InvertMarks},  // beside Trash: mark what stays, invert, F8
        {QKeySequence(Qt::Key_Asterisk), Command::InvertMarks},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A), Command::ClearMarks},
        {QKeySequence(Qt::Key_Backspace), Command::GoUp},
        {QKeySequence(Qt::Key_Left), Command::GoUp},
        {QKeySequence(Qt::Key_Right), Command::Activate},
        {QKeySequence(Qt::CTRL | Qt::Key_F4), Command::Preview},
        {QKeySequence(Qt::CTRL | Qt::Key_Q), Command::Preview},
        {QKeySequence(Qt::Key_Return), Command::Activate},
        {QKeySequence(Qt::Key_Enter), Command::Activate},
        {QKeySequence(Qt::Key_Escape), Command::Cancel},
        {QKeySequence(Qt::ALT | Qt::Key_F9), Command::MarkGlob},
        {QKeySequence(Qt::ALT | Qt::Key_F10), Command::UnmarkGlob},
        {QKeySequence(Qt::CTRL | Qt::Key_Equal), Command::MarkGlob},
        {QKeySequence(Qt::CTRL | Qt::Key_Plus), Command::MarkGlob},
        {QKeySequence(Qt::CTRL | Qt::Key_Minus), Command::UnmarkGlob},
        {QKeySequence(Qt::KeypadModifier | Qt::Key_Plus), Command::MarkGlob},  // keypads, where present
        {QKeySequence(Qt::KeypadModifier | Qt::Key_Minus), Command::UnmarkGlob},
        {QKeySequence(Qt::SHIFT | Qt::Key_F3), Command::OpenWith},
        {QKeySequence(Qt::SHIFT | Qt::Key_Return), Command::OpenWith},
        {QKeySequence(Qt::SHIFT | Qt::Key_Enter), Command::OpenWith},
        {QKeySequence(Qt::CTRL | Qt::Key_Space), Command::FocusCommandLine},
        {QKeySequence(Qt::CTRL | Qt::Key_C), Command::CopyClip},
        {QKeySequence(Qt::CTRL | Qt::Key_X), Command::CutClip},
        {QKeySequence(Qt::CTRL | Qt::Key_V), Command::Paste},
        {QKeySequence(Qt::CTRL | Qt::Key_L), Command::EditPath},
        {QKeySequence(Qt::ALT | Qt::Key_F1), Command::GoTo},
        {QKeySequence(Qt::CTRL | Qt::Key_G), Command::GoTo},
        {QKeySequence(Qt::CTRL | Qt::Key_F10), Command::LockTab},  // a locked tab shows as [name]
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L), Command::LockTab},
        {QKeySequence(Qt::ALT | Qt::Key_F2), Command::Properties},  // on the bar with the other panels
        {QKeySequence(Qt::ALT | Qt::Key_Return), Command::Properties},  // what other file managers use
        {QKeySequence(Qt::ALT | Qt::Key_Enter), Command::Properties},
        {QKeySequence(Qt::ALT | Qt::Key_F6), Command::Bookmark},
        {QKeySequence(Qt::CTRL | Qt::Key_D), Command::Bookmark},
        {QKeySequence(Qt::CTRL | Qt::Key_F6), Command::ToggleThumbnails},
        {QKeySequence(Qt::SHIFT | Qt::Key_F2), Command::MultiRename},
        {QKeySequence(Qt::SHIFT | Qt::Key_F5), Command::Sync},
        {QKeySequence(Qt::CTRL | Qt::Key_F3), Command::ToggleTree},
        {QKeySequence(Qt::CTRL | Qt::Key_F8), Command::Columns},
        {QKeySequence(Qt::ALT | Qt::Key_F5), Command::Pack},
        {QKeySequence(Qt::SHIFT | Qt::Key_F6), Command::Extract},
        {QKeySequence(Qt::CTRL | Qt::Key_Home), Command::PreviewFirst},
        {QKeySequence(Qt::CTRL | Qt::Key_PageUp), Command::PreviewPrev},
        {QKeySequence(Qt::CTRL | Qt::Key_PageDown), Command::PreviewNext},
        {QKeySequence(Qt::CTRL | Qt::Key_End), Command::PreviewLast},
        {QKeySequence(Qt::CTRL | Qt::Key_P), Command::PreviewPlay},
        {QKeySequence(Qt::CTRL | Qt::Key_0), Command::PreviewZoom},  // what viewers and browsers use
        {QKeySequence(Qt::CTRL | Qt::Key_M), Command::PreviewMute},
        {QKeySequence(Qt::CTRL | Qt::Key_F9), Command::ToggleHighlight},
        {QKeySequence(Qt::SHIFT | Qt::Key_F9), Command::Undo},
        {QKeySequence(Qt::CTRL | Qt::Key_Z), Command::Undo},
        {QKeySequence(Qt::SHIFT | Qt::Key_F10), Command::Redo},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), Command::Redo},
        {QKeySequence(Qt::ALT | Qt::Key_F3), Command::OpenTerminal},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F1), Command::Back},
        {QKeySequence(Qt::ALT | Qt::Key_Left), Command::Back},  // what browsers and file managers use
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F2), Command::Forward},
        {QKeySequence(Qt::ALT | Qt::Key_Right), Command::Forward},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F3), Command::SwapPanes},
        {QKeySequence(Qt::CTRL | Qt::Key_U), Command::SwapPanes},  // what other two-pane managers use
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F4), Command::OtherPaneHere},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F9), Command::MoveTabLeft},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_PageUp), Command::MoveTabLeft},  // as in browsers
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F10), Command::MoveTabRight},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_PageDown), Command::MoveTabRight},
        // Alt+Shift: what the four layers above had no key left for.
        {QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F1), Command::Collapse},
        {QKeySequence(Qt::SHIFT | Qt::Key_Left), Command::Collapse},
        {QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F2), Command::Expand},
        {QKeySequence(Qt::SHIFT | Qt::Key_Right), Command::Expand},
        {QKeySequence(Qt::SHIFT | Qt::Key_F7), Command::Link},  // F7 makes a folder, this a link
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F5), Command::CopyPath},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), Command::CopyPath},  // what other file managers use
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F6), Command::CopyName},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F7), Command::Restore},
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F8), Command::EmptyTrash},
    };
    return t;
}

} // namespace

Command lookup(const QKeySequence& key)
{
    for (const auto& [seq, cmd] : table())
        if (seq == key)
            return cmd;
    return Command::None;
}

Command lookup(const QKeyEvent* event)
{
    int key = event->key();
    Qt::KeyboardModifiers mods = event->modifiers();
    if (key == Qt::Key_Backtab) {
        key = Qt::Key_Tab;
        mods |= Qt::ShiftModifier;
    }
    // Keypad keys match their own entries first (Gray + and Gray -), then
    // the plain ones, so keypad arrows still navigate.
    if (mods & Qt::KeypadModifier) {
        const Command keypad = lookup(QKeySequence(QKeyCombination(mods, Qt::Key(key)).toCombined()));
        if (keypad != Command::None)
            return keypad;
        mods &= ~Qt::KeypadModifier;
    }
    const Command direct = lookup(QKeySequence(QKeyCombination(mods, Qt::Key(key)).toCombined()));
    if (direct != Command::None)
        return direct;
    // A shifted symbol such as * arrives with Shift set; the table lists it bare.
    if ((mods & Qt::ShiftModifier) && !event->text().isEmpty() && !event->text().at(0).isLetter())
        return lookup(QKeySequence(QKeyCombination(mods & ~Qt::ShiftModifier, Qt::Key(key)).toCombined()));
    return Command::None;
}

QString label(Command command)
{
    switch (command) {
    case Command::Help: return QStringLiteral("Help");
    case Command::Rename: return QStringLiteral("Rename");
    case Command::View: return QStringLiteral("View");
    case Command::Edit: return QStringLiteral("Edit");
    case Command::Copy: return QStringLiteral("Copy");
    case Command::Move: return QStringLiteral("Move");
    case Command::Mkdir: return QStringLiteral("Mkdir");
    case Command::Trash: return QStringLiteral("Trash");
    case Command::Menu: return QStringLiteral("Menu");
    case Command::Quit: return QStringLiteral("Quit");
    case Command::NewFile: return QStringLiteral("NewFile");
    case Command::DeletePermanent: return QStringLiteral("Delete");
    case Command::Find: return QStringLiteral("Find");
    case Command::HideLeft: return QStringLiteral("Left");
    case Command::HideRight: return QStringLiteral("Right");
    case Command::SwitchPane: return QStringLiteral("Switch pane");
    case Command::FocusTree: return QStringLiteral("Tree");
    case Command::NewTab: return QStringLiteral("New tab");
    case Command::CloseTab: return QStringLiteral("Close tab");
    case Command::NextTab: return QStringLiteral("Next tab");
    case Command::PrevTab: return QStringLiteral("Previous tab");
    case Command::ToggleHidden: return QStringLiteral("Hidden");
    case Command::Reload: return QStringLiteral("Reload");
    case Command::Mark: return QStringLiteral("Select");
    case Command::MarkUp: return QStringLiteral("Select");
    case Command::MarkToggle: return QStringLiteral("Select");
    case Command::MarkAll: return QStringLiteral("Select all");
    case Command::InvertMarks: return QStringLiteral("Invert");
    case Command::ClearMarks: return QStringLiteral("Clear marks");
    case Command::GoUp: return QStringLiteral("Up");
    case Command::Activate: return QStringLiteral("Enter");
    case Command::Preview: return QStringLiteral("Preview");
    case Command::ToggleSizes: return QStringLiteral("Sizes");
    case Command::Cancel: return QStringLiteral("Cancel");
    case Command::MarkGlob: return QStringLiteral("Select");
    case Command::UnmarkGlob: return QStringLiteral("Deselect");
    case Command::OpenWith: return QStringLiteral("Open with");
    case Command::FocusCommandLine: return QStringLiteral("Command line");
    case Command::CopyClip: return QStringLiteral("Copy to clipboard");
    case Command::CutClip: return QStringLiteral("Cut to clipboard");
    case Command::Paste: return QStringLiteral("Paste");
    case Command::EditPath: return QStringLiteral("Path");
    case Command::GoTo: return QStringLiteral("Go to");
    case Command::LockTab: return QStringLiteral("Lock");
    case Command::Properties: return QStringLiteral("Properties");
    case Command::Bookmark: return QStringLiteral("Bookmark");
    case Command::ToggleThumbnails: return QStringLiteral("Thumbs");
    case Command::MultiRename: return QStringLiteral("Multi-rename");
    case Command::Sync: return QStringLiteral("Sync");
    case Command::About: return QStringLiteral("About");
    case Command::ToggleTree: return QStringLiteral("Tree");
    case Command::Pack: return QStringLiteral("Pack");
    case Command::Extract: return QStringLiteral("Extract");
    case Command::PreviewFirst: return QStringLiteral("First page");
    case Command::PreviewPrev: return QStringLiteral("Previous page");
    case Command::PreviewNext: return QStringLiteral("Next page");
    case Command::PreviewLast: return QStringLiteral("Last page");
    case Command::PreviewPlay: return QStringLiteral("Play");
    case Command::PreviewZoom: return QStringLiteral("Zoom");
    case Command::PreviewMute: return QStringLiteral("Mute");
    case Command::Columns: return QStringLiteral("Columns");
    case Command::Undo: return QStringLiteral("Undo");
    case Command::Redo: return QStringLiteral("Redo");
    case Command::ToggleHighlight: return QStringLiteral("Syntax");
    case Command::OpenTerminal: return QStringLiteral("Terminal");
    case Command::Back: return QStringLiteral("Back");
    case Command::Forward: return QStringLiteral("Forward");
    case Command::Restore: return QStringLiteral("Restore");
    case Command::EmptyTrash: return QStringLiteral("Empty trash");
    case Command::CopyPath: return QStringLiteral("Copy path");
    case Command::CopyName: return QStringLiteral("Copy name");
    case Command::Link: return QStringLiteral("Link");
    case Command::SwapPanes: return QStringLiteral("Swap");
    case Command::Collapse: return QStringLiteral("Collapse");
    case Command::Expand: return QStringLiteral("Expand");
    case Command::MoveTabLeft: return QStringLiteral("Tab left");
    case Command::MoveTabRight: return QStringLiteral("Tab right");
    case Command::OtherPaneHere: return QStringLiteral("Other here");
    case Command::None: return {};
    }
    return {};
}

namespace {
const std::vector<std::pair<Command, const char*>>& names()
{
    static const std::vector<std::pair<Command, const char*>> n = {
        {Command::Help, "Help"}, {Command::Rename, "Rename"}, {Command::View, "View"}, {Command::Edit, "Edit"},
        {Command::Copy, "Copy"}, {Command::Move, "Move"}, {Command::Mkdir, "Mkdir"}, {Command::Trash, "Trash"},
        {Command::Menu, "Menu"}, {Command::Quit, "Quit"}, {Command::NewFile, "NewFile"},
        {Command::DeletePermanent, "DeletePermanent"}, {Command::Find, "Find"}, {Command::HideLeft, "HideLeft"},
        {Command::HideRight, "HideRight"}, {Command::SwitchPane, "SwitchPane"}, {Command::FocusTree, "FocusTree"},
        {Command::NewTab, "NewTab"}, {Command::CloseTab, "CloseTab"}, {Command::NextTab, "NextTab"},
        {Command::PrevTab, "PrevTab"}, {Command::ToggleHidden, "ToggleHidden"}, {Command::Reload, "Reload"},
        {Command::Mark, "Mark"}, {Command::MarkUp, "MarkUp"}, {Command::MarkToggle, "MarkToggle"}, {Command::MarkAll, "MarkAll"},
        {Command::InvertMarks, "InvertMarks"}, {Command::ClearMarks, "ClearMarks"}, {Command::GoUp, "GoUp"},
        {Command::Activate, "Activate"},
        {Command::Preview, "Preview"}, {Command::ToggleSizes, "ToggleSizes"}, {Command::Cancel, "Cancel"},
        {Command::MarkGlob, "MarkGlob"}, {Command::UnmarkGlob, "UnmarkGlob"}, {Command::OpenWith, "OpenWith"},
        {Command::FocusCommandLine, "FocusCommandLine"}, {Command::CopyClip, "CopyClip"},
        {Command::CutClip, "CutClip"}, {Command::Paste, "Paste"}, {Command::EditPath, "EditPath"},
        {Command::GoTo, "GoTo"}, {Command::LockTab, "LockTab"}, {Command::Properties, "Properties"},
        {Command::Bookmark, "Bookmark"}, {Command::ToggleThumbnails, "ToggleThumbnails"},
        {Command::MultiRename, "MultiRename"}, {Command::Sync, "Sync"}, {Command::About, "About"},
        {Command::ToggleTree, "ToggleTree"}, {Command::Pack, "Pack"}, {Command::Extract, "Extract"},
        {Command::PreviewFirst, "PreviewFirst"}, {Command::PreviewPrev, "PreviewPrev"},
        {Command::PreviewNext, "PreviewNext"}, {Command::PreviewLast, "PreviewLast"},
        {Command::PreviewPlay, "PreviewPlay"}, {Command::PreviewZoom, "PreviewZoom"},
        {Command::PreviewMute, "PreviewMute"},
        {Command::Columns, "Columns"},
        {Command::Undo, "Undo"}, {Command::Redo, "Redo"}, {Command::ToggleHighlight, "ToggleHighlight"},
        {Command::OpenTerminal, "OpenTerminal"}, {Command::Back, "Back"}, {Command::Forward, "Forward"},
        {Command::Restore, "Restore"}, {Command::EmptyTrash, "EmptyTrash"},
        {Command::CopyPath, "CopyPath"}, {Command::CopyName, "CopyName"}, {Command::Link, "Link"},
        {Command::SwapPanes, "SwapPanes"}, {Command::OtherPaneHere, "OtherPaneHere"},
        {Command::MoveTabLeft, "MoveTabLeft"}, {Command::MoveTabRight, "MoveTabRight"},
        {Command::Collapse, "Collapse"}, {Command::Expand, "Expand"},
    };
    return n;
}
} // namespace

QString name(Command command)
{
    for (const auto& [c, n] : names())
        if (c == command)
            return QString::fromLatin1(n);
    return {};
}

Command fromName(const QString& text)
{
    for (const auto& [c, n] : names())
        if (text == QLatin1String(n))
            return c;
    return Command::None;
}

QList<QPair<QString, QStringList>> defaults()
{
    QList<QPair<QString, QStringList>> out;
    for (const auto& [c, n] : names()) {
        QStringList seqs;
        for (const auto& [seq, cmd] : table())
            if (cmd == c)
                seqs << seq.toString(QKeySequence::PortableText);
        out.append({QString::fromLatin1(n), seqs});
    }
    return out;
}

QList<Config::RetiredKey> retiredDefaults()
{
    const QString v05 = QStringLiteral("0.5"), v07 = QStringLiteral("0.7"), v08 = QStringLiteral("0.8");
    const QString v085 = QStringLiteral("0.8.5"), v095 = QStringLiteral("0.9.5");
    // As the first run wrote them (portable text: Insert is "Ins").
    return {{QStringLiteral("Mark"), QKeySequence(Qt::Key_Insert).toString(QKeySequence::PortableText), v05},  // Shift+Down joined it
            {QStringLiteral("About"), QString(), v07},  // it got Shift+F1; an empty line unbinds
            {QStringLiteral("Properties"), QStringLiteral("Alt+Return;Alt+Enter"), v08},  // Alt+F2 joined them
            // 0.8: each got its place on a function key layer
            {QStringLiteral("ToggleHidden"), QStringLiteral("Ctrl+H"), v08},
            {QStringLiteral("Preview"), QStringLiteral("Ctrl+Q"), v08},
            {QStringLiteral("OpenWith"), QStringLiteral("Shift+Return;Shift+Enter"), v08},
            {QStringLiteral("GoTo"), QStringLiteral("Ctrl+G"), v08},
            {QStringLiteral("Bookmark"), QStringLiteral("Ctrl+D"), v08},
            // 0.8.5: the marks got Alt+F8 to Alt+F10
            {QStringLiteral("InvertMarks"), QStringLiteral("*"), v085},
            {QStringLiteral("MarkGlob"), QStringLiteral("Ctrl+=;Ctrl++;Num++"), v085},
            {QStringLiteral("UnmarkGlob"), QStringLiteral("Ctrl+-;Num+-"), v085},
            // 0.9.5: the Ctrl layer in two blocks, the parts of the window
            // (F1 to F4) and the settings of the tab (F5 to F10)
            {QStringLiteral("ToggleTree"), QStringLiteral("Ctrl+F5"), v095},
            {QStringLiteral("Preview"), QStringLiteral("Ctrl+F8;Ctrl+Q"), v095},
            {QStringLiteral("ToggleSizes"), QStringLiteral("Ctrl+F3"), v095},
            {QStringLiteral("ToggleThumbnails"), QStringLiteral("Ctrl+F4"), v095},
            {QStringLiteral("Columns"), QStringLiteral("Ctrl+F6"), v095},
            {QStringLiteral("LockTab"), QStringLiteral("Ctrl+Shift+L"), v095}};
}

QList<QKeySequence> keysOf(Command command)
{
    QList<QKeySequence> out;
    for (const auto& [seq, cmd] : table())
        if (cmd == command)
            out << seq;
    return out;
}

QKeySequence shownKey(Command command)
{
    const QList<QKeySequence> keys = keysOf(command);
    for (const QKeySequence& k : keys)
        if (k[0].key() >= Qt::Key_F1 && k[0].key() <= Qt::Key_F35)
            return k;
    for (const QKeySequence& k : keys)
        if (k[0].key() == Qt::Key_Return)
            return k;
    return keys.value(0);
}

QList<Command> allCommands()
{
    QList<Command> out;
    for (const auto& [c, n] : names())
        out << c;
    return out;
}

QStringList applyBindings(const QHash<QString, QStringList>& bindings)
{
    QStringList problems;
    static const std::vector<std::pair<QKeySequence, Command>> defaults = table();
    auto& t = table();
    t = defaults;
    for (auto it = bindings.cbegin(); it != bindings.cend(); ++it)
        if (fromName(it.key()) == Command::None)
            problems << QStringLiteral("unknown command %1").arg(it.key());
    // In the order of the table, never the hash's: who wins a key that
    // two lines name is the same on every start.
    QHash<QKeySequence, Command> taken;  // by a line that differs from its default
    for (const auto& [cmd, latin] : names()) {
        const QString line = QString::fromLatin1(latin);
        const auto it = bindings.constFind(line);
        if (it == bindings.cend())
            continue;
        std::vector<QKeySequence> seqs;
        bool ok = true;
        for (const QString& text : it.value()) {
            const QKeySequence seq(text.trimmed(), QKeySequence::PortableText);
            // Qt turns text it cannot read into Key_unknown, not an empty sequence.
            if (seq.isEmpty() || seq[0].key() == Qt::Key_unknown) {
                problems << QStringLiteral("%1: cannot read key %2").arg(line, text);
                ok = false;
            } else {
                seqs.push_back(seq);
            }
        }
        std::vector<QKeySequence> usual;
        for (const auto& entry : defaults)
            if (entry.second == cmd)
                usual.push_back(entry.first);
        if (!ok || seqs == usual)
            continue;  // a line at its default asks for nothing
        std::erase_if(t, [cmd](const auto& entry) { return entry.second == cmd; });
        for (const QKeySequence& seq : seqs) {
            if (const Command first = taken.value(seq, Command::None); first != Command::None && first != cmd) {
                problems << QStringLiteral("%1 does not get %2: %3 has it").arg(line, seq.toString(), name(first));
                continue;
            }
            for (const auto& entry : t)  // one command per key: say whose key this was
                if (entry.first == seq && entry.second != cmd)
                    problems << QStringLiteral("%1 takes %2 from %3").arg(line, seq.toString(), name(entry.second));
            std::erase_if(t, [&seq](const auto& entry) { return entry.first == seq; });
            t.emplace_back(seq, cmd);
            taken.insert(seq, cmd);
        }
    }
    return problems;
}

} // namespace keymap
