#pragma once
#include <algorithm>
#include <vector>

namespace keel::app {
struct Pane;
inline Pane* ResolveTransferTarget(const std::vector<Pane*>& visible, Pane* source, Pane* marked) {
    if (!source || std::find(visible.begin(), visible.end(), source) == visible.end()) return nullptr;
    if (marked && marked != source && std::find(visible.begin(), visible.end(), marked) != visible.end())
        return marked;
    if (visible.size() == 2) return visible[0] == source ? visible[1] : visible[0];
    return nullptr;
}

// How the copy/move commands are named. Two visible panes always offer the
// other pane. Three or more offer only a marked pane.
enum class TransferOfferKind { None, Peer, Marked };

struct TransferOffer {
    TransferOfferKind kind = TransferOfferKind::None;
    Pane* dest = nullptr;
};

inline TransferOffer ResolveTransferOffer(const std::vector<Pane*>& visible, Pane* source, Pane* marked) {
    TransferOffer offer;
    if (visible.size() == 2) offer.kind = TransferOfferKind::Peer;
    else if (visible.size() > 2 && marked && marked != source &&
             std::find(visible.begin(), visible.end(), marked) != visible.end())
        offer.kind = TransferOfferKind::Marked;
    if (offer.kind != TransferOfferKind::None) offer.dest = ResolveTransferTarget(visible, source, marked);
    if (!offer.dest) offer.kind = TransferOfferKind::None;
    return offer;
}
}
