#pragma once
#include "tasks_adapter.h"
namespace keel::extensions::native {
TasksBackend MakeTasksBackend(HWND owner);
}
