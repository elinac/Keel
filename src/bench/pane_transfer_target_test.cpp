#include "../app/pane_transfer_target.h"
#include <cstdio>
namespace keel::app { struct Pane {}; }
int main() {
    using namespace keel::app;
    Pane a, b, c, hidden;
    int failures = 0;
    auto check = [&](bool ok, const char* name) { std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name); failures += !ok; };
    check(ResolveTransferTarget({&a, &b}, &a, nullptr) == &b, "left to right without marker");
    check(ResolveTransferTarget({&a, &b}, &b, nullptr) == &a, "right to left without marker");
    check(ResolveTransferTarget({&a, &b}, &b, &b) == &a, "marked source uses other pane");
    check(ResolveTransferTarget({&a, &b}, &a, &hidden) == &b, "hidden target is ignored");
    check(!ResolveTransferTarget({&a}, &a, nullptr), "single pane has no target");
    check(!ResolveTransferTarget({&a, &b, &c}, &a, nullptr), "three panes require explicit target");
    check(ResolveTransferTarget({&a, &b, &c}, &a, &c) == &c, "explicit visible target respected");
    const TransferOffer peer = ResolveTransferOffer({&a, &b}, &a, nullptr);
    check(peer.kind == TransferOfferKind::Peer && peer.dest == &b, "two panes offer the other side");
    const TransferOffer marked_source = ResolveTransferOffer({&a, &b}, &b, &b);
    check(marked_source.kind == TransferOfferKind::Peer && marked_source.dest == &a,
          "two panes stay the other side when the source is marked");
    const TransferOffer unmarked = ResolveTransferOffer({&a, &b, &c}, &a, nullptr);
    check(unmarked.kind == TransferOfferKind::None && !unmarked.dest, "three panes hide without a mark");
    const TransferOffer marked = ResolveTransferOffer({&a, &b, &c}, &a, &c);
    check(marked.kind == TransferOfferKind::Marked && marked.dest == &c, "three panes offer the marked pane");
    const TransferOffer single = ResolveTransferOffer({&a}, &a, nullptr);
    check(single.kind == TransferOfferKind::None && !single.dest, "one pane offers nothing");
    return failures ? 1 : 0;
}
