// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - original vector icon set (inline SVG) and tool cursors.
#pragma once

#include "Tool.h"

#include <QCursor>
#include <QIcon>
#include <QString>

#include <string>

namespace forma {

namespace Icons {

QIcon get(const QString& name);
QPixmap pixmap(const QString& name, int size);
QCursor toolCursor(ToolId id);
QString toolIconName(ToolId id);
// The icon for an entity class's marker, from what the class calls for (EntityClass::icon). A class whose icon is
// not drawn here gets the plain point-entity one.
QString entityIconName(const std::string& classname);

} // namespace Icons

} // namespace forma
