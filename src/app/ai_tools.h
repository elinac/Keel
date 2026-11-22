// ai_tools.h - The first batch of AI tools, registered on the tool broker.
//
//   keel.get_context     Read    the window's state, as get_state      (UI thread)
//   keel.list_folder     Read    a folder's items, paged             (ai_tools_fs.h)
//   keel.search          Read    Keel's file name index
//   keel.get_properties  Read    file system and shell properties    (ai_tools_fs.h)
//   keel.reveal          View    open the items' folder and select them (UI thread)
//   keel.create_zip      Create  a new archive; one undo step "New zip by {client}"
//   keel.undo_last       Undo    the newest AI change (a zip, a run_actions call), never the user's
//   keel.find_actions    Read    the action table, with what AI apps may run   (ai_tools_actions.h, P5)
//   keel.run_actions     View    steps of the action table; each checked against ai.json's
//                                 mcp_allow, asking in Keel where its group asks
//   keel.describe_extension_api       Read  public manifest contract (no window or file access)
//   keel.validate_extension_manifest  Read  validate supplied JSON text (no loading or execution)
//   keel.get_extension_template       Read  return validated built-in manifest text (no execution)
//
// reveal needs 查看与界面 and create_zip 新建 switched on (P5).
//
// The broker runs each call on its own thread; tools that need a window post
// to Keel's host window (ai_tools_ui.h) and never block the UI thread.
#pragma once
#include "ai_broker.h"
#include "ai_settings.h"
#include <functional>
#include <memory>
#include <cstdint>
#include <windows.h>

namespace keel::ops { class OpsManager; }
namespace keel::index { class IndexClient; }

namespace keel::app::ai {

struct AiToolsHost {
    HWND ui_window = nullptr;               // Keel's host window (WM_AI_UI_TASK)
    ops::OpsManager* ops = nullptr;         // create_zip's undo step, undo_last
    index::IndexClient* index = nullptr;    // search
    // ai.json as the service has it now, and storing an always-allow rule
    // (P5: run_actions' 始终允许这个文件夹). Unset: defaults, no rules kept.
    std::function<std::shared_ptr<const Settings>()> settings;
    std::function<void(AllowRule)> add_rule;
};

// Before broker.Start. `broker` and everything in `host` outlive the broker's
// calls (StopAiService stops the broker before Keel tears them down).
void RegisterAiTools(ToolBroker& broker, const AiToolsHost& host);

// WM_INDEX_SEARCH, before the UI takes the result: true when request_id is an
// AI search's (its tool takes the result), so the UI must ignore it.
bool ClaimAiIndexResult(uint32_t request_id);

} // namespace keel::app::ai
