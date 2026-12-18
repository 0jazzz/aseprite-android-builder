// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "dlgs/file_dialog.h"

namespace dlgs {

// Android has no system file dialog process (the X11 implementation
// shells out to zenity/kdialog). Returning nullptr makes Aseprite
// fall back to its built-in file selector, which works directly on
// Android filesystem paths (e.g. the external files directory).
FileDialogRef FileDialog::makeX11(const Spec& spec)
{
  (void)spec;
  return nullptr;
}

} // namespace dlgs
