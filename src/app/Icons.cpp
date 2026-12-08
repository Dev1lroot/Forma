// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Icons.h"
#include "Theme.h"

#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QScreen>
#include <QSvgRenderer>

namespace forma::Icons {

namespace {

// All icons use a 24x24 view box. Drawn from scratch for Forma.
const char* svgFor(const QString& n) {
    static const QHash<QString, const char*> map = {
        {"history_first", R"svg(<path d="M5 5 L5 19" stroke="#1d3b66" stroke-width="2.2" stroke-linecap="round"/><path d="M19 5 L8 12 L19 19 Z" fill="#3b6fb6" stroke="#1d3b66" stroke-width=".8" stroke-linejoin="round"/>)svg"},
        {"history_last", R"svg(<path d="M19 5 L19 19" stroke="#1d3b66" stroke-width="2.2" stroke-linecap="round"/><path d="M5 5 L16 12 L5 19 Z" fill="#3b6fb6" stroke="#1d3b66" stroke-width=".8" stroke-linejoin="round"/>)svg"},
        {"history", R"svg(<circle cx="12" cy="12" r="9" fill="#fff" stroke="#334" stroke-width="1.4"/><path d="M12 6.5 L12 12 L16 14.5" stroke="#334" stroke-width="1.8" stroke-linecap="round" fill="none"/>)svg"},
        {"light_point", R"svg(<circle cx="12" cy="12" r="5" fill="#f7cd46" stroke="#7d5e0c" stroke-width="1"/><path d="M12 2 L12 5 M12 19 L12 22 M2 12 L5 12 M19 12 L22 12 M5 5 L7 7 M17 17 L19 19 M19 5 L17 7 M7 17 L5 19" stroke="#b78a10" stroke-width="1.6" stroke-linecap="round"/>)svg"},
        {"light_spot", R"svg(<path d="M8 2.5 L16 2.5 L14.5 8 L9.5 8 Z" fill="#556" stroke="#223" stroke-width="1"/><path d="M9.5 8 L14.5 8 L21 21.5 L3 21.5 Z" fill="#f7e08a" stroke="#b78a10" stroke-width="1" stroke-linejoin="round"/>)svg"},
        {"light_directional", R"svg(<circle cx="5.5" cy="5.5" r="3.5" fill="#f7cd46" stroke="#7d5e0c" stroke-width="1"/><path d="M9 11 L19 21 M13 7 L21 15 M7 13 L15 21" stroke="#b78a10" stroke-width="1.5" stroke-linecap="round"/>)svg"},
        {"look_through", R"svg(<path d="M2 12 C5.5 6 18.5 6 22 12 C18.5 18 5.5 18 2 12 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.2" stroke-linejoin="round"/><circle cx="12" cy="12" r="3.6" fill="#2f7de1" stroke="#1d3b66" stroke-width="1"/><circle cx="12" cy="12" r="1.4" fill="#222"/>)svg"},
        {"component", R"svg(<path d="M12 3 L20.5 7.5 L12 12 L3.5 7.5 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M3.5 7.5 L12 12 L12 21 L3.5 16.5 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M12 12 L20.5 7.5 L20.5 16.5 L12 21 Z" fill="#8ea0b5" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/>)svg"},
        {"eye", R"svg(<path d="M2 12 C5.5 6 18.5 6 22 12 C18.5 18 5.5 18 2 12 Z" fill="#fff" stroke="#222" stroke-width="1.4" stroke-linejoin="round"/><circle cx="12" cy="12" r="3.3" fill="#222"/>)svg"},
        {"lock", R"svg(<path d="M7.5 11 L7.5 8 A4.5 4.5 0 0 1 16.5 8 L16.5 11" fill="none" stroke="#222" stroke-width="1.8"/><rect x="5" y="11" width="14" height="10" rx="1.5" fill="#f2c230" stroke="#222" stroke-width="1.2"/>)svg"},
        {"layer_add", R"svg(<path d="M3 15 L12 19.5 L21 15 M3 11 L12 15.5 L21 11 L12 6.5 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M18 2 L18 9 M14.5 5.5 L21.5 5.5" stroke="#2fae3a" stroke-width="2.2" stroke-linecap="round"/>)svg"},
        {"layer_delete", R"svg(<path d="M3 15 L12 19.5 L21 15 M3 11 L12 15.5 L21 11 L12 6.5 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M15 3 L21 9 M21 3 L15 9" stroke="#d6262e" stroke-width="2.2" stroke-linecap="round"/>)svg"},
        {"anim_first", R"svg(<path d="M6 5 L6 19" stroke="#222" stroke-width="2.2" stroke-linecap="round"/><path d="M19 5 L8.5 12 L19 19 Z" fill="#2f7de1" stroke="#222" stroke-width="1" stroke-linejoin="round"/>)svg"},
        {"anim_prevkey", R"svg(<path d="M15 5 L5 12 L15 19 Z" fill="#2f7de1" stroke="#222" stroke-width="1" stroke-linejoin="round"/><circle cx="19" cy="12" r="2.5" fill="#222"/>)svg"},
        {"anim_nextkey", R"svg(<path d="M9 5 L19 12 L9 19 Z" fill="#2f7de1" stroke="#222" stroke-width="1" stroke-linejoin="round"/><circle cx="5" cy="12" r="2.5" fill="#222"/>)svg"},
        {"anim_play", R"svg(<path d="M7 4 L20 12 L7 20 Z" fill="#2fae3a" stroke="#222" stroke-width="1.2" stroke-linejoin="round"/>)svg"},
        {"anim_pause", R"svg(<rect x="6" y="5" width="4.5" height="14" fill="#2f7de1" stroke="#222" stroke-width="1"/><rect x="13.5" y="5" width="4.5" height="14" fill="#2f7de1" stroke="#222" stroke-width="1"/>)svg"},
        {"anim_loop", R"svg(<path d="M5 13 A7 6 0 0 1 17.5 8.2" fill="none" stroke="#222" stroke-width="1.8" stroke-linecap="round"/><path d="M19 11 A7 6 0 0 1 6.5 15.8" fill="none" stroke="#222" stroke-width="1.8" stroke-linecap="round"/><path d="M15 5.5 L19.5 8.5 L15 11 Z" fill="#2f7de1"/><path d="M9 13 L4.5 15.5 L9 18.5 Z" fill="#2f7de1"/>)svg"},
        {"anim_key", R"svg(<rect x="3" y="4" width="18" height="16" fill="#dfe6ee" stroke="#222" stroke-width="1.1"/><circle cx="12" cy="14" r="3.5" fill="#222"/><path d="M12 2 L12 8 M9 5 L15 5" stroke="#2fae3a" stroke-width="2" stroke-linecap="round"/>)svg"},
        {"anim_unkey", R"svg(<rect x="3" y="4" width="18" height="16" fill="#dfe6ee" stroke="#222" stroke-width="1.1"/><circle cx="12" cy="14" r="3.5" fill="none" stroke="#222" stroke-width="1.4"/><path d="M9 5 L15 5" stroke="#d6262e" stroke-width="2" stroke-linecap="round"/>)svg"},
        {"anim_tween", R"svg(<rect x="2.5" y="7" width="19" height="10" fill="#9fc7f5" stroke="#222" stroke-width="1"/><circle cx="5" cy="14" r="1.8" fill="#222"/><path d="M7.5 12 L18.5 12 M15.5 9.5 L18.5 12 L15.5 14.5" fill="none" stroke="#222" stroke-width="1.3"/>)svg"},
        {"anim_autokey", R"svg(<circle cx="12" cy="12" r="8.5" fill="#d6262e" stroke="#222" stroke-width="1.1"/><circle cx="12" cy="12" r="3.2" fill="#fff"/>)svg"},
        {"fx_detriangulate", R"svg(<path d="M3 20 L12 4 L21 20 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.2" stroke-linejoin="round"/><path d="M12 4 L9 20 M12 4 L15 20" stroke="#d6262e" stroke-width="1" stroke-dasharray="1.6 1.4"/>)svg"},
        {"fx_screw", R"svg(<g stroke="#223" stroke-width="1.1" stroke-linejoin="round"><path d="M7 3 H17 V6 H7 Z" fill="#8ea0b5"/><path d="M9 6 H15 V21 H9 Z" fill="#b9c4d1"/><path d="M8 8.5 L16 7.5 M8 11.5 L16 10.5 M8 14.5 L16 13.5 M8 17.5 L16 16.5 M8 20.5 L16 19.5" fill="none" stroke-width="1.4" stroke-linecap="round"/></g>)svg"},
        {"part_screw", R"svg(<g stroke="#223" stroke-width="1.1" stroke-linejoin="round"><path d="M5 2.5 H19 V7 H5 Z" fill="#8ea0b5"/><path d="M9.5 2.5 V7 M14.5 2.5 V7" fill="none" stroke-width="0.9"/><path d="M9 7 H15 V19.5 L12 22 L9 19.5 Z" fill="#b9c4d1"/><path d="M8.5 9.5 L15.5 8.5 M8.5 12.5 L15.5 11.5 M8.5 15.5 L15.5 14.5 M8.5 18.5 L15.5 17.5" fill="none" stroke-width="1.3" stroke-linecap="round"/></g>)svg"},
        {"part_nut", R"svg(<path d="M12 2.5 L20.2 7.25 V16.75 L12 21.5 L3.8 16.75 V7.25 Z" fill="#8ea0b5" stroke="#223" stroke-width="1.2" stroke-linejoin="round"/><circle cx="12" cy="12" r="4.6" fill="#fff" stroke="#223" stroke-width="1.1"/><path d="M8.6 10.6 A4.6 4.6 0 0 1 15.4 10.6" fill="none" stroke="#223" stroke-width="0.9" stroke-dasharray="1.2 1"/>)svg"},
        {"part_washer", R"svg(<circle cx="12" cy="12" r="9" fill="#b9c4d1" stroke="#223" stroke-width="1.2"/><circle cx="12" cy="12" r="4" fill="#fff" stroke="#223" stroke-width="1.1"/>)svg"},
        {"part_bevel", R"svg(<path d="M4 17 L12 21 L20 17 L18 12 L12 14.5 L6 12 Z" fill="#8ea0b5" stroke="#223" stroke-width="1.1" stroke-linejoin="round"/><path d="M6 12 L7.5 8 L9 12.8 M9.8 13.2 L11 9 L12.2 13.6 M13 13.4 L14.5 9 L15.6 12.8 M16.4 12.4 L17.5 8.4 L18 12" fill="none" stroke="#223" stroke-width="1.1" stroke-linejoin="round"/><path d="M12 21 L12 14.5" stroke="#223" stroke-width="0.9"/>)svg"},
        {"part_rack", R"svg(<path d="M2.5 20 V12 H4 L5.5 7 H8 L9.5 12 H11 L12.5 7 H15 L16.5 12 H18 L19.5 7 H21.5 V20 Z" fill="#8ea0b5" stroke="#223" stroke-width="1.1" stroke-linejoin="round"/><path d="M2.5 9.5 H21.5" stroke="#d04040" stroke-width="0.9" stroke-dasharray="1.6 1.2"/>)svg"},
        {"fx_slicer", R"svg(<g stroke="#223" stroke-width="1.1" stroke-linejoin="round"><path d="M3 8 L10 5 L10 12 L3 15 Z" fill="#b9c4d1"/><path d="M10 5 L14 7 L14 14 L10 12 Z" fill="#8ea0b5"/><path d="M13 9 L18 7 L18 14 L13 16 Z" fill="#b9c4d1"/><path d="M18 7 L21 8.5 L21 15.5 L18 14 Z" fill="#8ea0b5"/></g><path d="M11.5 3 L11.5 21" stroke="#d04040" stroke-width="1.4" stroke-dasharray="2 1.5"/>)svg"},
        {"fx_gear", R"svg(<path d="M19.6 12.0 L19.5 13.1 L21.7 14.3 L20.5 17.2 L18.1 16.6 L17.4 17.4 L16.6 18.1 L17.2 20.5 L14.3 21.7 L13.1 19.5 L12.0 19.6 L10.9 19.5 L9.7 21.7 L6.8 20.5 L7.4 18.1 L6.6 17.4 L5.9 16.6 L3.5 17.2 L2.3 14.3 L4.5 13.1 L4.4 12.0 L4.5 10.9 L2.3 9.7 L3.5 6.8 L5.9 7.4 L6.6 6.6 L7.4 5.9 L6.8 3.5 L9.7 2.3 L10.9 4.5 L12.0 4.4 L13.1 4.5 L14.3 2.3 L17.2 3.5 L16.6 5.9 L17.4 6.6 L18.1 7.4 L20.5 6.8 L21.7 9.7 L19.5 10.9 Z" fill="#8ea0b5" stroke="#223" stroke-width="1.1" stroke-linejoin="round"/><circle cx="12" cy="12" r="3" fill="#fff" stroke="#223" stroke-width="1.1"/>)svg"},
        {"fx_hollow", R"svg(<rect x="3" y="4" width="18" height="16" rx="1.5" fill="#8ea0b5" stroke="#222" stroke-width="1.2"/><rect x="7" y="8" width="10" height="8" rx="1" fill="#fff" stroke="#222" stroke-width="1"/>)svg"},
        {"fx_thicken", R"svg(<path d="M3 17 A9 9 0 0 1 21 17 L17 17 A5 5 0 0 0 7 17 Z" fill="#8ea0b5" stroke="#222" stroke-width="1.2" stroke-linejoin="round"/><path d="M3 20 H7 M17 20 H21 M5 19 V21 M19 19 V21" stroke="#d04040" stroke-width="1"/>)svg"},
        {"fx_solidify", R"svg(<path d="M12 3 L20.5 7.5 L12 12 L3.5 7.5 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M3.5 7.5 L12 12 L12 21 L3.5 16.5 Z" fill="#8ea0b5" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M12 12 L20.5 7.5 L20.5 16.5 L12 21 Z" fill="#5f7590" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M14.5 13 L18.5 11 M14.5 16 L18.5 14" stroke="#fff" stroke-width="1"/>)svg"},
        {"spawn_place", R"svg(<ellipse cx="12" cy="19" rx="8" ry="3" fill="#9fd89a" stroke="#223" stroke-width="1"/><circle cx="12" cy="5.5" r="2.6" fill="#4d9a48" stroke="#223" stroke-width="1"/><path d="M8.5 16.5 L9.5 10 Q12 8.6 14.5 10 L15.5 16.5 Z" fill="#4d9a48" stroke="#223" stroke-width="1" stroke-linejoin="round"/><path d="M16 19 L22 19 M19.5 17 L22 19 L19.5 21" fill="none" stroke="#223" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"/>)svg"},
        {"camera_place", R"svg(<rect x="2.5" y="7" width="13" height="10" rx="1.5" fill="#6d7c8e" stroke="#223" stroke-width="1"/><path d="M15.5 10.5 L21.5 7.5 L21.5 16.5 L15.5 13.5 Z" fill="#b9c4d1" stroke="#223" stroke-width="1" stroke-linejoin="round"/><circle cx="6" cy="4.5" r="2.2" fill="none" stroke="#223" stroke-width="1"/><circle cx="11.5" cy="4.5" r="2.2" fill="none" stroke="#223" stroke-width="1"/>)svg"},
        {"select", R"svg(<path d="M6 2.5 L6 19 L10 15.2 L12.8 21.5 L15.6 20.3 L12.9 14.2 L18.2 14.2 Z" fill="#111" stroke="#fff" stroke-width="1.1" stroke-linejoin="round"/>)svg"},
        {"eraser", R"svg(<g transform="rotate(-38 12 12)"><rect x="3" y="8" width="18" height="8.5" rx="1.6" fill="#f08a96" stroke="#7a2a33" stroke-width="1"/><rect x="3" y="8" width="6.5" height="8.5" rx="1.4" fill="#f4f1ec" stroke="#7a2a33" stroke-width="1"/><path d="M11 9.2 L19.5 9.2" stroke="#fbd0d6" stroke-width="1.2"/></g>)svg"},
        {"paint", R"svg(<path d="M4.5 10.5 L11 4 L18.5 11.5 L12 18 Z" fill="#cfd8e3" stroke="#334" stroke-width="1"/><path d="M4.5 10.5 L11 4 L13 6 L6.5 12.5 Z" fill="#9fb2c8"/><path d="M11 4 C9 1.5 6 2 5.5 4" fill="none" stroke="#334" stroke-width="1"/><path d="M18.5 11.5 C21 14.5 21.5 17 19.8 18.4 C18.2 19.6 16.8 17.6 17.5 15.5 Z" fill="#2f7de1" stroke="#1a4f96" stroke-width=".8"/><rect x="3" y="19.5" width="10" height="2.5" rx="1" fill="#2f7de1"/>)svg"},
        {"line", R"svg(<g transform="rotate(45 12 12)"><rect x="9.6" y="1.5" width="4.8" height="15" fill="#f2c230" stroke="#6b5310" stroke-width=".9"/><rect x="9.6" y="1.5" width="4.8" height="3" fill="#e57b8c" stroke="#6b5310" stroke-width=".9"/><path d="M9.6 16.5 L12 22 L14.4 16.5 Z" fill="#f4dfb0" stroke="#6b5310" stroke-width=".9"/><path d="M11.2 20.2 L12 22 L12.8 20.2 Z" fill="#222"/></g>)svg"},
        {"bone", R"svg(<path d="M6 18 L18 6" stroke="#2896e6" stroke-width="3" stroke-linecap="round"/><circle cx="5" cy="19" r="3" fill="#fff" stroke="#222" stroke-width="1.2"/><circle cx="19" cy="5" r="2.2" fill="#2fae3a" stroke="#222" stroke-width="1"/><path d="M13 3 L21 3 L21 11" fill="none" stroke="#222" stroke-width="1" stroke-dasharray="1.5 1.2"/>)svg"},
        {"curve3d", R"svg(<path d="M3 19 L21 5" stroke="#d6262e" stroke-width="1" stroke-dasharray="2 1.5"/><path d="M3 19 C6 6 15 22 21 5" fill="none" stroke="#222" stroke-width="1.7" stroke-linecap="round"/><g stroke="#222" stroke-width=".7"><rect x="1.5" y="17.5" width="3" height="3" fill="#2fae3a"/><rect x="6.2" y="11.9" width="3" height="3" fill="#2fae3a"/><rect x="12.8" y="11.8" width="3" height="3" fill="#e0302a"/><rect x="19.5" y="3.5" width="3" height="3" fill="#2fae3a"/></g><path d="M14.3 11 L14.3 4.5 M12.8 6 L14.3 4.5 L15.8 6" fill="none" stroke="#2f7de1" stroke-width="1.2" stroke-linecap="round"/>)svg"},
        {"freehand", R"svg(<path d="M2.5 18 C5 10 8 22 11 14 C13.5 7 16 16 21.5 6" fill="none" stroke="#d6262e" stroke-width="2" stroke-linecap="round"/><circle cx="2.5" cy="18" r="1.4" fill="#222"/>)svg"},
        {"rectangle", R"svg(<rect x="3.5" y="5.5" width="17" height="13" fill="#dfe6ee" stroke="#222" stroke-width="1.4"/><path d="M3.5 18.5 L20.5 5.5" stroke="#d6262e" stroke-width="1.1" stroke-dasharray="2 1.5"/><circle cx="3.5" cy="18.5" r="1.8" fill="#d6262e"/><circle cx="20.5" cy="5.5" r="1.8" fill="#d6262e"/>)svg"},
        {"circle", R"svg(<circle cx="12" cy="12" r="8.5" fill="#dfe6ee" stroke="#222" stroke-width="1.4"/><path d="M12 12 L20.5 12" stroke="#d6262e" stroke-width="1.2"/><circle cx="12" cy="12" r="1.6" fill="#d6262e"/>)svg"},
        {"polygon", R"svg(<path d="M12 3 L19.8 7.5 L19.8 16.5 L12 21 L4.2 16.5 L4.2 7.5 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.4" stroke-linejoin="round"/><circle cx="12" cy="12" r="1.6" fill="#d6262e"/>)svg"},
        {"arc", R"svg(<path d="M3.5 18 A9 9 0 0 1 20.5 18" fill="none" stroke="#222" stroke-width="1.6"/><path d="M3.5 18 L20.5 18" stroke="#d6262e" stroke-width="1" stroke-dasharray="2 1.5"/><circle cx="3.5" cy="18" r="1.8" fill="#d6262e"/><circle cx="20.5" cy="18" r="1.8" fill="#d6262e"/><circle cx="12" cy="9.5" r="1.4" fill="#2f7de1"/>)svg"},
        {"pushpull", R"svg(<path d="M3 13 L12 9 L21 13 L12 17 Z" fill="#f3f3f3" stroke="#222" stroke-width="1"/><path d="M3 13 L3 18 L12 22 L12 17 Z" fill="#b9c4d1" stroke="#222" stroke-width="1"/><path d="M12 17 L12 22 L21 18 L21 13 Z" fill="#8ea0b5" stroke="#222" stroke-width="1"/><path d="M12 13 L12 3.5" stroke="#d6262e" stroke-width="2.2"/><path d="M8.3 6.5 L12 2 L15.7 6.5 Z" fill="#d6262e"/>)svg"},
        {"move", R"svg(<g fill="#d6262e" stroke="#7d1015" stroke-width=".7" stroke-linejoin="round"><path d="M12 1.5 L15.5 5.5 L13.3 5.5 L13.3 10.7 L18.5 10.7 L18.5 8.5 L22.5 12 L18.5 15.5 L18.5 13.3 L13.3 13.3 L13.3 18.5 L15.5 18.5 L12 22.5 L8.5 18.5 L10.7 18.5 L10.7 13.3 L5.5 13.3 L5.5 15.5 L1.5 12 L5.5 8.5 L5.5 10.7 L10.7 10.7 L10.7 5.5 L8.5 5.5 Z"/></g>)svg"},
        {"rotate", R"svg(<path d="M2.5 18.0 L2.5 16.5 A9.5 9.5 0 0 1 21.5 16.5 L21.5 18.0 Z" fill="#f2c230" fill-opacity=".55" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M21.50 16.50 L18.90 16.50 M21.18 14.04 L19.73 14.43 M20.23 11.75 L18.93 12.50 M18.72 9.78 L16.88 11.62 M16.75 8.27 L16.00 9.57 M14.46 7.32 L14.07 8.77 M12.00 7.00 L12.00 9.60 M9.54 7.32 L9.93 8.77 M7.25 8.27 L8.00 9.57 M5.28 9.78 L7.12 11.62 M3.77 11.75 L5.07 12.50 M2.82 14.04 L4.27 14.43 M2.50 16.50 L5.10 16.50" stroke="#222" stroke-width=".8"/><path d="M17.20 16.50 A5.2 5.2 0 0 0 14.76 12.09" fill="none" stroke="#2f7de1" stroke-width="1.2"/><path d="M12.00 16.50 L18.09 6.75" stroke="#d6262e" stroke-width="1.8" stroke-linecap="round"/><circle cx="12" cy="16.5" r="1.5" fill="#fff" stroke="#222" stroke-width="1"/>)svg"}, // a protractor
        {"scale", R"svg(<rect x="3" y="9" width="12" height="12" fill="#dfe6ee" stroke="#222" stroke-width="1.2"/><rect x="3" y="3" width="18" height="18" fill="none" stroke="#222" stroke-width="1" stroke-dasharray="2 1.5"/><path d="M10 14 L19 5" stroke="#d6262e" stroke-width="2"/><path d="M14.5 4 L20.5 3.5 L20 9.5 Z" fill="#d6262e"/><rect x="1.8" y="19.8" width="2.6" height="2.6" fill="#2fae3a"/><rect x="19.6" y="1.6" width="2.6" height="2.6" fill="#2fae3a"/>)svg"},
        {"roundcorners", R"svg(<path d="M3 21 L3 11 A8 8 0 0 1 11 3 L21 3" fill="none" stroke="#222" stroke-width="1.6"/><path d="M3 21 L3 3 L21 3" fill="none" stroke="#d6262e" stroke-width="1" stroke-dasharray="2 1.5"/><path d="M5.3 5.3 L8.4 8.4" stroke="#2f7de1" stroke-width="1.4"/><circle cx="11" cy="11" r="1.5" fill="#2f7de1"/><circle cx="3" cy="11" r="1.6" fill="#d6262e"/><circle cx="11" cy="3" r="1.6" fill="#d6262e"/>)svg"},
        {"traceimage", R"svg(<rect x="2.5" y="3.5" width="19" height="17" fill="#e8f1fb" stroke="#556" stroke-width="1"/><path d="M5 18 L9.5 10 L12.5 14.5 L15 11.5 L19 18 Z" fill="#9fb4c9"/><path d="M5 18 L9.5 10 L12.5 14.5 L15 11.5 L19 18 Z" fill="none" stroke="#d6262e" stroke-width="1.5" stroke-linejoin="round"/><circle cx="16.5" cy="7.5" r="1.8" fill="#f2c230"/>)svg"},
        {"textureposition", R"svg(<path d="M3 7 L17 4 L21 17 L7 20 Z" fill="#cfe0f2" stroke="#222" stroke-width="1.1"/><path d="M6.5 10.5 L18 8 M8 15 L19.5 12.5 M9 6 L12 18.8 M14 5 L16.8 17.8" stroke="#7d93ad" stroke-width=".8"/><path d="M3 7 L17 4 L21 17 L7 20 Z" fill="none" stroke="#f07800" stroke-width="1.2"/><rect x="1.2" y="5.2" width="3.6" height="3.6" fill="#fff" stroke="#b05a00" stroke-width=".9"/><rect x="19.2" y="15.2" width="3.6" height="3.6" fill="#fff" stroke="#b05a00" stroke-width=".9"/>)svg"},
        {"bend", R"svg(<path d="M3 21 L3 15 L9 15 C14.5 15 15 10.5 15 8 L15 3 L21 3 L21 8 C21 16 16 21 9 21 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.2" stroke-linejoin="round"/><path d="M6 18 L9 18 C15 18 18 14 18 8 L18 6" fill="none" stroke="#d6262e" stroke-width="1.3" stroke-dasharray="2 1.4"/>)svg"},
        {"character", R"svg(<ellipse cx="12" cy="22" rx="7" ry="1.6" fill="#9aa5b1"/><circle cx="12" cy="5" r="3.2" fill="#f0c9a0" stroke="#5e4022" stroke-width="1"/><path d="M7.5 19.5 L9 9.8 Q12 8.3 15 9.8 L16.5 19.5 L13.6 19.5 L12 14 L10.4 19.5 Z" fill="#2f7de1" stroke="#1d4f8f" stroke-width="1" stroke-linejoin="round"/>)svg"},
        {"effects", R"svg(<path d="M12 2 L14 9 L21 11 L14 13 L12 20 L10 13 L3 11 L10 9 Z" fill="#f2c230" stroke="#6b5310" stroke-width="1" stroke-linejoin="round"/><path d="M19 16 L20 19 L23 20 L20 21 L19 24 L18 21 L15 20 L18 19 Z" fill="#2f7de1"/>)svg"},
        {"fx_noise", R"svg(<path d="M2 16 L5 10 L8 14 L11 6 L14 13 L17 8 L19.5 12 L22 9" fill="none" stroke="#2f7de1" stroke-width="1.8" stroke-linejoin="round"/><path d="M2 21 L22 21" stroke="#556" stroke-width="1.2"/>)svg"},
        {"fx_blur", R"svg(<path d="M3 20 L3 11 Q3 6 8 6 L21 6 L21 20 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.2"/><path d="M3 11 L3 6 L8 6" fill="none" stroke="#d6262e" stroke-width="1" stroke-dasharray="1.5 1.2"/>)svg"},
        {"fx_voxelate", R"svg(<g stroke="#223" stroke-width="1" stroke-linejoin="round"><path d="M3 9 L9 6 L15 9 L9 12 Z" fill="#eef2f6"/><path d="M3 9 L3 16 L9 19 L9 12 Z" fill="#b9c4d1"/><path d="M15 9 L15 16 L9 19 L9 12 Z" fill="#8ea0b5"/><path d="M12 7.5 L12 3 L18 1.5 L21 4 L21 11 L15 13" fill="#dfe6ee"/></g>)svg"},
        {"fx_polygons", R"svg(<path d="M12 3 L19.5 7.5 L19.5 16.5 L12 21 L4.5 16.5 L4.5 7.5 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.3"/><path d="M12 3 L12 21 M4.5 7.5 L19.5 16.5 M19.5 7.5 L4.5 16.5" stroke="#6d7c8e" stroke-width=".9"/>)svg"},
        {"mountain", R"svg(<path d="M1.5 21 L8.5 9.5 L11.5 13.5 L15.5 6 L22.5 21 Z" fill="#8fbf6a" stroke="#3d5e26" stroke-width="1" stroke-linejoin="round"/><path d="M13.2 10.3 L15.5 6 L17.6 10.4 L16.2 9.6 L15 11 L14 9.7 Z" fill="#fff"/><path d="M1.5 21 L22.5 21" stroke="#3d5e26" stroke-width="1.2"/><path d="M5 9 L5 2.5" stroke="#d6262e" stroke-width="1.8"/><path d="M2.4 5 L5 1.5 L7.6 5 Z" fill="#d6262e"/>)svg"},
        {"pit", R"svg(<path d="M1.5 12 L6 12 C8 12 8.5 20 12 20 C15.5 20 16 12 18 12 L22.5 12 L22.5 21.5 L1.5 21.5 Z" fill="#b48a5a" stroke="#5e4022" stroke-width="1" stroke-linejoin="round"/><path d="M1.5 12 L6 12 C8 12 8.5 20 12 20 C15.5 20 16 12 18 12 L22.5 12" fill="none" stroke="#3d5e26" stroke-width="1.6"/><path d="M12 2 L12 10.5" stroke="#2f7de1" stroke-width="1.8"/><path d="M9.4 8.2 L12 11.8 L14.6 8.2 Z" fill="#2f7de1"/>)svg"},
        {"flatten", R"svg(<path d="M1.5 17 C4 13 6 19 9 15.5 L15 15.5 C18 19 20 13 22.5 17 L22.5 21.5 L1.5 21.5 Z" fill="#b48a5a" stroke="#5e4022" stroke-width="1" stroke-linejoin="round"/><path d="M8 15.5 L16 15.5" stroke="#2fae3a" stroke-width="1.8"/><path d="M6 12 L18 12 L16.5 13.6 L7.5 13.6 Z" fill="#cfd8e3" stroke="#334" stroke-width=".9"/><path d="M12 12 L12 7 L15.5 7 L15.5 4.5" fill="none" stroke="#334" stroke-width="1.4"/><rect x="13.5" y="1.8" width="5" height="3" rx="1.2" fill="#c7843a" stroke="#6b4a1c" stroke-width=".8"/>)svg"},
        {"surfacepainter", R"svg(<path d="M1.5 21.5 L1.5 16 C6 14.5 10 17 14 15.5 C17 14.4 20 15.5 22.5 14.5 L22.5 21.5 Z" fill="#b48a5a" stroke="#5e4022" stroke-width=".9"/><path d="M3 17 L2.2 12.5 M4.5 16.6 L4.6 11 M6 16.8 L7.3 12.2 M8.5 17 L8 13.2 M10 16.8 L11.2 12.6" stroke="#2fae3a" stroke-width="1.3" stroke-linecap="round"/><path d="M17.5 15 L17.5 11" stroke="#6b4a1c" stroke-width="1.6"/><path d="M17.5 2.5 L21.5 11.5 L13.5 11.5 Z" fill="#2d7a3a" stroke="#1d4b25" stroke-width=".8" stroke-linejoin="round"/><circle cx="12.5" cy="18.6" r="1.4" fill="#9a958e" stroke="#555" stroke-width=".6"/>)svg"},
        {"waterbrush", R"svg(<path d="M1.5 21.5 L1.5 13 L5 13 C6 17.5 18 17.5 19 13 L22.5 13 L22.5 21.5 Z" fill="#b48a5a" stroke="#5e4022" stroke-width=".9"/><path d="M5.6 14.5 C8 17 16 17 18.4 14.5 Z" fill="#3a8fd0" stroke="#1d5a8a" stroke-width=".8"/><path d="M12 2 C12 2 7.5 7.5 7.5 10 C7.5 12.5 9.5 14 12 14 C14.5 14 16.5 12.5 16.5 10 C16.5 7.5 12 2 12 2 Z" fill="#4aa3e0" stroke="#1d5a8a" stroke-width=".9"/><path d="M10 10.5 C10 9.5 10.5 8.6 11.2 8" stroke="#fff" stroke-width="1" fill="none" stroke-linecap="round"/>)svg"},
        {"texturebrush", R"svg(<path d="M1.5 21.5 L1.5 15 C5 12.5 8 17 12 14.5 C15 12.6 18 15 22.5 13 L22.5 21.5 Z" fill="#b48a5a" stroke="#5e4022" stroke-width=".9"/><path d="M1.5 17.5 C5 15.5 8 19.5 12 17 C14.5 15.5 16 17.5 18 17" fill="none" stroke="#2fae3a" stroke-width="2.6" stroke-linecap="round" opacity=".85"/><path d="M14 11.5 L20.5 2.5 L22 3.6 L16 12.6 Z" fill="#c7843a" stroke="#6b4a1c" stroke-width=".8"/><path d="M13.2 10.8 L16.8 13.3 L15.6 15 L12 12.5 Z" fill="#aab" stroke="#445" stroke-width=".7"/><path d="M12 12.5 L15.6 15 C14.5 17 12 17.5 10 16.5 C11.5 15.5 11.3 13.8 12 12.5 Z" fill="#2fae3a" stroke="#1d6b25" stroke-width=".7"/>)svg"},
        {"solid_union", R"svg(<path d="M3 3 L15 3 L15 9 L21 9 L21 21 L9 21 L9 15 L3 15 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.3" stroke-linejoin="round"/><path d="M15 9 L15 15 L9 15" fill="none" stroke="#6d7c8e" stroke-width=".8" stroke-dasharray="1.6 1.2"/>)svg"},
        {"solid_intersect", R"svg(<path d="M3 3 L15 3 L15 15 L3 15 Z" fill="none" stroke="#8a8f96" stroke-width="1" stroke-dasharray="2 1.5"/><path d="M9 9 L21 9 L21 21 L9 21 Z" fill="none" stroke="#8a8f96" stroke-width="1" stroke-dasharray="2 1.5"/><path d="M9 9 L15 9 L15 15 L9 15 Z" fill="#2f7de1" stroke="#222" stroke-width="1.3"/>)svg"},
        {"solid_subtract", R"svg(<path d="M15 9 L21 9 L21 21 L9 21 L9 15 L15 15 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.3" stroke-linejoin="round"/><path d="M3 3 L15 3 L15 15 L3 15 Z" fill="none" stroke="#d6262e" stroke-width="1.1" stroke-dasharray="2 1.5"/>)svg"},
        {"solid_trim", R"svg(<path d="M15 9 L21 9 L21 21 L9 21 L9 15 L15 15 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.3" stroke-linejoin="round"/><path d="M3 3 L15 3 L15 15 L3 15 Z" fill="#f2f2f2" stroke="#222" stroke-width="1.3"/><path d="M15 9 L15 15 L9 15" fill="none" stroke="#d6262e" stroke-width="1.4"/>)svg"},
        {"solid_knife", R"svg(<path d="M4 7 L14 4 L14 20 L4 17 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M14 4 L20 6 L20 22 L14 20 Z" fill="#8ea0b5" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M1.5 12.5 L22.5 9.5 L22.5 13 L1.5 16 Z" fill="#2f7de1" fill-opacity=".55" stroke="#d6262e" stroke-width="1"/>)svg"},
        {"solid_split", R"svg(<path d="M3 3 L15 3 L15 9 L9 9 L9 15 L3 15 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M15 9 L21 9 L21 21 L9 21 L9 15 L15 15 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.1" stroke-linejoin="round"/><path d="M9 9 L15 9 L15 15 L9 15 Z" fill="#2f7de1" stroke="#222" stroke-width="1.1"/><path d="M9 9 L15 15 M15 9 L9 15" stroke="#d6262e" stroke-width=".9"/>)svg"},
        {"followme", R"svg(<path d="M5 19 L5 9 Q5 5 9 5 L20 5" fill="none" stroke="#d6262e" stroke-width="1.4" stroke-dasharray="2 1.5"/><path d="M2 21.5 L8 21.5 L8 16.5 L2 16.5 Z" fill="#b9c4d1" stroke="#222" stroke-width="1.1"/><path d="M2.5 13 L7.5 13 M2.5 11 L7.5 11 M3 9 Q4 6 6.5 4.5 M5 8 Q6 6.2 7.8 5.4" stroke="#8ea0b5" stroke-width="1"/><path d="M18 2 L22.5 5 L18 8 Z" fill="#d6262e"/>)svg"},
        {"offset", R"svg(<rect x="2.5" y="3.5" width="19" height="17" rx="1" fill="#dfe6ee" stroke="#222" stroke-width="1.3"/><rect x="7" y="8" width="10" height="8" fill="#fff" stroke="#d6262e" stroke-width="1.6"/><path d="M4 12 L7 12" stroke="#2f7de1" stroke-width="1.2"/>)svg"},
        {"tape", R"svg(<circle cx="10" cy="12" r="7.5" fill="#f2c230" stroke="#6b5310" stroke-width="1.1"/><circle cx="10" cy="12" r="2.5" fill="#6b5310"/><path d="M10 19.5 L22 19.5 L22 16.5 L14 16.5" fill="#f7e7a6" stroke="#6b5310" stroke-width="1"/><path d="M16 16.5 L16 18 M18 16.5 L18 18.5 M20 16.5 L20 18" stroke="#6b5310" stroke-width=".8"/>)svg"},
        {"orbit", R"svg(<circle cx="12" cy="12" r="5" fill="#cfd8e3" stroke="#334" stroke-width="1"/><path d="M3 13 C3 6 21 6 21 13" fill="none" stroke="#d6262e" stroke-width="1.9"/><path d="M18.4 11 L21.6 14.6 L23 9.8 Z" fill="#d6262e"/><path d="M21 11 C21 18 3 18 3 11" fill="none" stroke="#2f7de1" stroke-width="1.9"/><path d="M5.6 13 L2.4 9.4 L1 14.2 Z" fill="#2f7de1"/>)svg"},
        {"pan", R"svg(<path d="M7 21 C4.5 18 3.5 15 4 13 C4.3 11.8 5.8 11.6 6.6 12.6 L8 14.5 L8 5.2 C8 3.8 10.2 3.8 10.2 5.2 L10.2 11 L10.2 3.6 C10.2 2.2 12.5 2.2 12.5 3.6 L12.5 11 L12.5 4.4 C12.5 3 14.7 3 14.7 4.4 L14.7 11.2 L14.7 6.2 C14.7 4.8 16.9 4.8 16.9 6.2 L16.9 15 C16.9 18 15.6 20 14.8 21 Z" fill="#f6d2b0" stroke="#7a4d28" stroke-width="1" stroke-linejoin="round"/>)svg"},
        {"zoom", R"svg(<circle cx="9.5" cy="9.5" r="6.5" fill="#e8f1fb" stroke="#334" stroke-width="1.8"/><path d="M14.5 14.5 L21.5 21.5" stroke="#334" stroke-width="3" stroke-linecap="round"/><path d="M6.5 9.5 L12.5 9.5 M9.5 6.5 L9.5 12.5" stroke="#d6262e" stroke-width="1.6"/>)svg"},
        {"zoomwindow", R"svg(<rect x="2" y="2" width="13" height="13" fill="none" stroke="#d6262e" stroke-width="1.2" stroke-dasharray="2 1.5"/><circle cx="12" cy="12" r="5" fill="#e8f1fb" stroke="#334" stroke-width="1.6"/><path d="M15.8 15.8 L21.5 21.5" stroke="#334" stroke-width="2.8" stroke-linecap="round"/>)svg"},
        {"zoomextents", R"svg(<circle cx="11" cy="11" r="5" fill="#e8f1fb" stroke="#334" stroke-width="1.6"/><path d="M14.7 14.7 L19 19" stroke="#334" stroke-width="2.6" stroke-linecap="round"/><g fill="#d6262e"><path d="M1.5 1.5 L7 2.5 L2.5 7 Z"/><path d="M22.5 1.5 L21.5 7 L17 2.5 Z"/><path d="M1.5 22.5 L2.5 17 L7 21.5 Z"/><path d="M22.5 22.5 L17 21.5 L21.5 17 Z"/></g>)svg"},
        {"new", R"svg(<path d="M5 2.5 L14.5 2.5 L19.5 7.5 L19.5 21.5 L5 21.5 Z" fill="#fff" stroke="#445" stroke-width="1.1"/><path d="M14.5 2.5 L14.5 7.5 L19.5 7.5" fill="#dde" stroke="#445" stroke-width="1"/><circle cx="17.5" cy="17.5" r="4" fill="#2fae3a"/><path d="M17.5 15.3 L17.5 19.7 M15.3 17.5 L19.7 17.5" stroke="#fff" stroke-width="1.5"/>)svg"},
        {"open", R"svg(<path d="M2 6 L9 6 L11 8 L20 8 L20 19 L2 19 Z" fill="#e7b84b" stroke="#7a5a12" stroke-width="1"/><path d="M2 19 L5.5 11 L23 11 L20 19 Z" fill="#f6d27a" stroke="#7a5a12" stroke-width="1"/>)svg"},
        {"save", R"svg(<path d="M3 3 L18 3 L21 6 L21 21 L3 21 Z" fill="#3b6fb6" stroke="#1d3b66" stroke-width="1"/><rect x="6.5" y="3" width="10" height="6.5" fill="#eef2f7"/><rect x="13" y="4" width="2.2" height="4.4" fill="#3b6fb6"/><rect x="6" y="13" width="12" height="8" fill="#fff"/><path d="M8 15.5 L16 15.5 M8 18 L16 18" stroke="#aab" stroke-width=".9"/>)svg"},
        {"cut", R"svg(<circle cx="6.5" cy="17.5" r="3.2" fill="none" stroke="#334" stroke-width="1.8"/><circle cx="17.5" cy="17.5" r="3.2" fill="none" stroke="#334" stroke-width="1.8"/><path d="M8.6 15 L17 3 M15.4 15 L7 3" stroke="#556" stroke-width="1.8"/>)svg"},
        {"copy", R"svg(<rect x="3" y="3" width="12" height="14" fill="#fff" stroke="#445" stroke-width="1.1"/><rect x="9" y="7" width="12" height="14" fill="#fff" stroke="#445" stroke-width="1.1"/><path d="M11.5 11 L18.5 11 M11.5 14 L18.5 14 M11.5 17 L16 17" stroke="#99a" stroke-width=".9"/>)svg"},
        {"paste", R"svg(<rect x="4" y="4" width="14" height="18" rx="1" fill="#c79a5a" stroke="#6b4a1c" stroke-width="1"/><rect x="8" y="2.5" width="6" height="3.5" rx="1" fill="#ddd" stroke="#555" stroke-width=".8"/><rect x="10" y="9" width="11" height="13" fill="#fff" stroke="#445" stroke-width="1"/>)svg"},
        {"delete", R"svg(<circle cx="12" cy="12" r="9" fill="#fff" stroke="#999" stroke-width="1.2"/><path d="M7.8 7.8 L16.2 16.2 M16.2 7.8 L7.8 16.2" stroke="#d6262e" stroke-width="2.4" stroke-linecap="round"/>)svg"},
        {"undo", R"svg(<path d="M9 5 L3.5 10 L9 15 L9 12 C14 11.5 18 13 20 18.5 C20 11 16 8 9 8 Z" fill="#3b6fb6" stroke="#1d3b66" stroke-width=".8" stroke-linejoin="round"/>)svg"},
        {"redo", R"svg(<path d="M15 5 L20.5 10 L15 15 L15 12 C10 11.5 6 13 4 18.5 C4 11 8 8 15 8 Z" fill="#3b6fb6" stroke="#1d3b66" stroke-width=".8" stroke-linejoin="round"/>)svg"},
        {"info", R"svg(<circle cx="12" cy="12" r="9.5" fill="#fff" stroke="#334" stroke-width="1.4"/><circle cx="12" cy="7" r="1.5" fill="#334"/><path d="M12 10.5 L12 17.5" stroke="#334" stroke-width="2.4" stroke-linecap="round"/>)svg"},
        {"import", R"svg(<path d="M4 14 L4 21 L20 21 L20 14" fill="none" stroke="#445" stroke-width="1.6"/><path d="M12 2.5 L12 15" stroke="#2fae3a" stroke-width="2.4"/><path d="M7.5 11 L12 16.5 L16.5 11 Z" fill="#2fae3a"/>)svg"},
        {"export", R"svg(<path d="M4 14 L4 21 L20 21 L20 14" fill="none" stroke="#445" stroke-width="1.6"/><path d="M12 16 L12 4" stroke="#d6262e" stroke-width="2.4"/><path d="M7.5 7.5 L12 2 L16.5 7.5 Z" fill="#d6262e"/>)svg"},
        {"view_iso", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#f2f2f2" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#c7d2de" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#9fb0c3" stroke="#222" stroke-width="1"/>)svg"},
        {"view_top", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#e33b3b" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#e8e8e8" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#d0d0d0" stroke="#222" stroke-width="1"/>)svg"},
        {"view_front", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#e8e8e8" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#e33b3b" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#d0d0d0" stroke="#222" stroke-width="1"/>)svg"},
        {"view_right", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#e8e8e8" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#d0d0d0" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#e33b3b" stroke="#222" stroke-width="1"/>)svg"},
        {"view_back", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#e8e8e8" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#d0d0d0" stroke="#222" stroke-width="1" stroke-dasharray="1.5 1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#d0d0d0" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 3 L12 12.5 L3 17 Z" fill="#e33b3b" fill-opacity=".85" stroke="#222" stroke-width=".8"/>)svg"},
        {"view_left", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#e8e8e8" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#d0d0d0" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#d0d0d0" stroke="#222" stroke-width="1"/><path d="M12 3 L21 7.5 L21 17 L12 12.5 Z" fill="#e33b3b" fill-opacity=".85" stroke="#222" stroke-width=".8"/>)svg"},
        {"style_xray", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#b8d4f2" fill-opacity=".6" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#8fb6e0" fill-opacity=".55" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#6f9fd3" fill-opacity=".55" stroke="#222" stroke-width="1"/><path d="M3 17 L12 12.5 L21 17 M12 12.5 L12 3" stroke="#222" stroke-width=".7" stroke-dasharray="1.2 1"/>)svg"},
        {"style_backedges", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#f2f2f2" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#dcdcdc" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#c4c4c4" stroke="#222" stroke-width="1"/><path d="M3 17 L12 12.5 L21 17 M12 12.5 L12 3" stroke="#555" stroke-width=".9" stroke-dasharray="1.4 1.2" opacity=".8"/>)svg"},
        {"style_wireframe", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z M3 7.5 L3 17 L12 21.5 L21 17 L21 7.5 M12 12 L12 21.5" fill="none" stroke="#222" stroke-width="1.1"/>)svg"},
        {"style_hiddenline", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#fff" stroke="#222" stroke-width="1.1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#fff" stroke="#222" stroke-width="1.1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#fff" stroke="#222" stroke-width="1.1"/>)svg"},
        {"style_shaded", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#9fd08a" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#76b35f" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#5a9446" stroke="#222" stroke-width="1"/>)svg"},
        {"style_textured", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#d9a066" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#b9733c" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#9b5a2c" stroke="#222" stroke-width="1"/><path d="M3 12.2 L12 16.7 L21 12.2 M7.5 9.7 L7.5 19.2 M16.5 9.7 L16.5 19.2 M7.5 5.2 L16.5 9.7 M16.5 5.2 L7.5 9.7" stroke="#f3e2c9" stroke-width=".8"/>)svg"},
        {"style_weights", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#f2c230" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#2f7de1" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#d6262e" stroke="#222" stroke-width="1"/><path d="M5 19 L19 5" stroke="#fff" stroke-width="1.6" stroke-linecap="round"/>)svg"},
        {"weightpaint", R"svg(<path d="M2 21 C6 17 9 21 13 18 C16 16 19 19 22 17 L22 22 L2 22 Z" fill="#d6262e"/><path d="M2 21 C6 17 9 21 13 18" fill="none" stroke="#f2c230" stroke-width="2"/><path d="M2 22 L8 20" stroke="#2f7de1" stroke-width="2"/><path d="M13 12 L20 3 L22 4.5 L15.5 13.5 Z" fill="#c7843a" stroke="#6b4a1c" stroke-width=".8"/><path d="M12 11.5 L16 14.5 C14.5 17 11.5 17.2 9.5 16 C11 15 11.2 13 12 11.5 Z" fill="#d6262e" stroke="#7d1015" stroke-width=".7"/><path d="M4 9 L9 4" stroke="#2896e6" stroke-width="2.4" stroke-linecap="round"/><circle cx="3.5" cy="9.5" r="1.8" fill="#fff" stroke="#222" stroke-width=".9"/>)svg"},
        {"style_mono", R"svg(<path d="M12 3 L21 7.5 L12 12 L3 7.5 Z" fill="#fff" stroke="#222" stroke-width="1"/><path d="M3 7.5 L12 12 L12 21.5 L3 17 Z" fill="#e2e2e2" stroke="#222" stroke-width="1"/><path d="M12 12 L21 7.5 L21 17 L12 21.5 Z" fill="#a4b2bb" stroke="#222" stroke-width="1"/>)svg"},
        {"perspective", R"svg(<path d="M3 20 L9 6 L15 6 L21 20 Z" fill="#dfe6ee" stroke="#222" stroke-width="1.1"/><path d="M12 6 L12 20 M6 13 L18 13" stroke="#888" stroke-width=".8"/>)svg"},
        {"parallel", R"svg(<rect x="4" y="5" width="16" height="15" fill="#dfe6ee" stroke="#222" stroke-width="1.1"/><path d="M12 5 L12 20 M4 12.5 L20 12.5" stroke="#888" stroke-width=".8"/>)svg"},
        {"help", R"svg(<circle cx="12" cy="12" r="9.5" fill="#3b6fb6" stroke="#1d3b66" stroke-width="1"/><path d="M9 9.2 C9 6.2 15 6.2 15 9.3 C15 11.6 12 11.6 12 14.2" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="17.3" r="1.3" fill="#fff"/>)svg"},
        {"materials", R"svg(<circle cx="9" cy="9" r="5.5" fill="#d6262e"/><circle cx="15" cy="9" r="5.5" fill="#2fae3a" fill-opacity=".85"/><circle cx="12" cy="14.5" r="5.5" fill="#2f7de1" fill-opacity=".8"/>)svg"},
        {"geo", R"svg(<circle cx="12" cy="12" r="9" fill="#fff" stroke="#556" stroke-width="1.3"/><path d="M3 12 L21 12 M12 3 C7 8 7 16 12 21 C17 16 17 8 12 3" fill="none" stroke="#556" stroke-width="1"/>)svg"},
        {"credits", R"svg(<circle cx="12" cy="12" r="9" fill="#fff" stroke="#556" stroke-width="1.3"/><path d="M15 9 C13.5 7 9 7.5 9 12 C9 16.5 13.5 17 15 15" fill="none" stroke="#556" stroke-width="1.6"/>)svg"},
    };
    auto it = map.find(n);
    return it == map.end() ? nullptr : it.value();
}

} // namespace

namespace {

QPixmap render(const QString& name, int size, qreal dpr, bool themed) {
    const char* body = svgFor(name);
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    if (!body) return pm;
    QByteArray inner(body);
    if (themed) inner = Theme::recolorSvg(inner, Theme::current());
    QByteArray svg = QByteArray("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>") + inner + "</svg>";
    QSvgRenderer r(svg);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    r.render(&p, QRectF(0, 0, size, size));
    return pm;
}

// Draws the named icon in the colours of the current theme each time it is
// asked for, so a change in Window -> Settings repaints every icon in place.
class ThemedIconEngine : public QIconEngine {
public:
    explicit ThemedIconEngine(QString name) : name_(std::move(name)) {}
    QIconEngine* clone() const override { return new ThemedIconEngine(name_); }
    QString key() const override { return QStringLiteral("gs-themed"); }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override { return scaledPixmap(size, mode, state, 1.0); }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
        const int s = std::max(1, std::min(size.width(), size.height()));
        const QString k = QStringLiteral("%1|%2|%3|%4").arg(s).arg(scale).arg(int(mode)).arg(Theme::revision());
        if (auto it = cache_.find(k); it != cache_.end()) return it.value();
        if (cacheRev_ != Theme::revision()) { cache_.clear(); cacheRev_ = Theme::revision(); }
        QPixmap pm = render(name_, s, scale, true);
        if (mode == QIcon::Disabled) {
            QPixmap faded(pm.size());
            faded.setDevicePixelRatio(pm.devicePixelRatio());
            faded.fill(Qt::transparent);
            QPainter p(&faded);
            p.setOpacity(0.35);
            p.drawPixmap(0, 0, pm);
            p.end();
            pm = faded;
        }
        cache_.insert(k, pm);
        return pm;
    }
    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
        p->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, dpr));
    }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
        const int s = std::min(size.width(), size.height());
        return QSize(s, s);
    }
    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override { return {{16, 16}, {20, 20}, {24, 24}, {32, 32}, {48, 48}}; }

private:
    QString name_;
    QHash<QString, QPixmap> cache_;
    int cacheRev_ = -1;
};

} // namespace

QPixmap pixmap(const QString& name, int size) {
    return render(name, size, qApp ? qApp->devicePixelRatio() : 1.0, true);
}

QIcon get(const QString& name) { return QIcon(new ThemedIconEngine(name)); }

QString toolIconName(ToolId id) {
    switch (id) {
    case ToolId::Select: return "select";
    case ToolId::Eraser: return "eraser";
    case ToolId::Paint: return "paint";
    case ToolId::Line: return "line";
    case ToolId::Freehand: return "freehand";
    case ToolId::Rectangle: return "rectangle";
    case ToolId::Circle: return "circle";
    case ToolId::Polygon: return "polygon";
    case ToolId::Arc: return "arc";
    case ToolId::Curve3D: return "curve3d";
    case ToolId::WeightPaint: return "weightpaint";
    case ToolId::Bone: return "bone";
    case ToolId::PushPull: return "pushpull";
    case ToolId::Move: return "move";
    case ToolId::Rotate: return "rotate";
    case ToolId::Scale: return "scale";
    case ToolId::Offset: return "offset";
    case ToolId::FollowMe: return "followme";
    case ToolId::Tape: return "tape";
    case ToolId::Orbit: return "orbit";
    case ToolId::Pan: return "pan";
    case ToolId::Zoom: return "zoom";
    case ToolId::ZoomWindow: return "zoomwindow";
    case ToolId::Mountain: return "mountain";
    case ToolId::Pit: return "pit";
    case ToolId::Flatten: return "flatten";
    case ToolId::TextureBrush: return "texturebrush";
    case ToolId::SurfacePainter: return "surfacepainter";
    case ToolId::WaterBrush: return "waterbrush";
    case ToolId::SolidUnion: return "solid_union";
    case ToolId::SolidIntersect: return "solid_intersect";
    case ToolId::SolidSubtract: return "solid_subtract";
    case ToolId::SolidTrim: return "solid_trim";
    case ToolId::SolidSplit: return "solid_split";
    case ToolId::SolidKnife: return "solid_knife";
    case ToolId::PlaceCharacter: return "character";
    case ToolId::Bend: return "bend";
    case ToolId::TexturePosition: return "textureposition";
    case ToolId::PlacePointLight: return "light_point";
    case ToolId::PlaceSpotLight: return "light_spot";
    case ToolId::PlaceDirectionalLight: return "light_directional";
    case ToolId::PlaceCamera: return "camera_place";
    case ToolId::PlaceSpawn: return "spawn_place";
    }
    return "select";
}

QCursor toolCursor(ToolId id) {
    // Cursor = small crosshair hotspot plus the tool icon to its lower right,
    // except for pointer-like tools whose icon tip is the hotspot.
    const int S = 32;
    qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap pm(QSize(S, S) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    auto icon = [&](const QString& n, int x, int y, int s) { p.drawPixmap(x, y, render(n, s, dpr, false)); };
    int hx = 0, hy = 0;
    switch (id) {
    case ToolId::Select:
        icon("select", 0, 0, 24);
        hx = 6; hy = 2;
        break;
    case ToolId::Line:
        icon("line", 0, 0, 24);
        hx = 3; hy = 21;
        break;
    case ToolId::Eraser:
        icon("eraser", 4, 4, 20);
        hx = 6; hy = 22;
        break;
    case ToolId::Paint:
        icon("paint", 4, 2, 22);
        hx = 22; hy = 20;
        break;
    case ToolId::Orbit:
    case ToolId::Pan:
    case ToolId::Zoom:
    case ToolId::ZoomWindow:
        icon(toolIconName(id), 4, 4, 24);
        hx = 16; hy = 16;
        break;
    default: {
        // Crosshair at (8,8) and the tool icon beside it.
        p.setPen(QPen(Qt::black, 1));
        p.drawLine(QPointF(8, 2), QPointF(8, 14));
        p.drawLine(QPointF(2, 8), QPointF(14, 8));
        p.setPen(QPen(Qt::white, 1));
        p.drawLine(QPointF(9, 3), QPointF(9, 6));
        icon(toolIconName(id), 12, 12, 18);
        hx = 8; hy = 8;
        break;
    }
    }
    p.end();
    return QCursor(pm, hx, hy);
}

} // namespace forma::Icons
