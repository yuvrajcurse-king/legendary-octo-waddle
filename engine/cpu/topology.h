#pragma once
// QUADREST Phase 3 - CPU topology (logical processor -> physical core, efficiency class) from the Windows topology API.
#include "intelligence/types.h"

namespace quadrest {
// Order matches the PDH "Processor Information" instances ("group,index" sorted), i.e. the order of Snapshot::perCore.
intel::CpuTopology detectCpuTopology();
}
