// The commands that ask Claude, see ClaudeClient.h.

#include "MainWindow.h"

#include <iterator>
#include <string>

#include "ClaudeClient.h"
#include "Settings.h"
#include "resource.h"

static_assert(IDM_CLAUDE_MODEL_FIRST + std::size(claude::kModels) == IDM_CLAUDE_MODEL_LAST + 1);

/// In the menu, with the names of the models.
void MainWindow::ShowClaudeModel()
{
    const HMENU menu = GetMenu(hwnd_);
    for (size_t i = 0; i < std::size(claude::kModels); ++i) {
        const claude::Model& model = claude::kModels[i];
        const std::wstring text = std::wstring(model.name) + L" (" + model.note + L")";
        const UINT id = IDM_CLAUDE_MODEL_FIRST + static_cast<UINT>(i);
        ModifyMenuW(menu, id, MF_BYCOMMAND | MF_STRING, id, text.c_str());
    }
    CheckMenuRadioItem(menu, IDM_CLAUDE_MODEL_FIRST, IDM_CLAUDE_MODEL_LAST,
                       IDM_CLAUDE_MODEL_FIRST + static_cast<UINT>(Settings::LoadClaudeModel()), MF_BYCOMMAND);
}
