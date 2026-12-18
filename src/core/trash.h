// The trash as GVfs shows it: trash:///, every trash folder of every
// volume in one list. Its entries can be deleted and moved out whole,
// never changed inside.
#pragma once

#include "core/location.h"

namespace core::trash {

inline Location root()
{
    return Location::fromUri(QStringLiteral("trash:///"));
}

// The trash itself or anything shown in it.
inline bool holds(const Location& item)
{
    return item.uri().startsWith(QLatin1String("trash:"));
}

// A folder whose rows are items of the trash: trash:/// or, by its real
// path, the files folder of a trash folder as the freedesktop
// specification lays it out.
inline bool lists(const Location& dir)
{
    if (dir == root())
        return true;
    const QByteArray path = dir.path();
    return path.endsWith("/Trash/files") || (path.endsWith("/files") && path.contains("/.Trash"));
}

} // namespace core::trash
