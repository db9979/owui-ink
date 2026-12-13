// SPDX-License-Identifier: MIT
#include "ui_impl.h"

namespace owui::ui {
void Ui::Impl::BuildNotes() { BuildStatusBar(root); Header(root, "Notizen"); }
void Ui::Impl::BuildLibrary() { BuildStatusBar(root); Header(root, "Bibliothek"); }
}  // namespace owui::ui
