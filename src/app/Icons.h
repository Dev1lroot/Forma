// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - original vector icon set (inline SVG) and tool cursors.
#pragma once

#include "Tool.h"

#include <QCursor>
#include <QIcon>
#include <QString>

namespace forma {

namespace Icons {

QIcon get(const QString& name);
QPixmap pixmap(const QString& name, int size);
QCursor toolCursor(ToolId id);
QString toolIconName(ToolId id);

} // namespace Icons

} // namespace forma
