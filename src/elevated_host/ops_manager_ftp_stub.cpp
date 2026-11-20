// ops_manager_ftp_stub.cpp - the elevated host links ops_manager.cpp but never
// receives pulse:ftp: requests (FTP runs in the main process, ops_manager_ftp_transfer.cpp).
// These answer the references so a stray request fails visibly instead of hanging.
#include "../ops/ops_manager.h"

#include "../common/localization.h"

namespace pulse::ops {

void OpsManager::RunFtpTransfer(const OpRequest&, uint64_t) {
    SetStatus([&](OpStatus& st) {
        st.active = false;
        ++st.completed_ops;
        st.phase = OpPhase::Failed;
        st.last_error = l10n::Get(l10n::StringId::OpFailed).c_str();
        st.summary = st.last_error;
    });
    transfer_active_.store(false);
}

void OpsManager::RunFtpItemOp(const OpRequest& req, uint64_t task_id) {
    RunFtpTransfer(req, task_id);
}

} // namespace pulse::ops
