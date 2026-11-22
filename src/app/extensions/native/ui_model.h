#pragma once
#include "../../../../sdk/native/include/keel/ui_model.h"
#include "../ui_tree.h"
#include <set>
#include <string>
namespace keel::extensions::native {
// Transactional: output and commands are unchanged on rejection.
KeelStatus ConvertUiModel(const KeelUiModelTree *input, UiTree &output, std::set<std::string> &commands,
                           std::string &error);
} // namespace keel::extensions::native
