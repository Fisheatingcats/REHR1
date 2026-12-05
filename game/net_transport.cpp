#include "game/net_transport.hpp"

#include <utility>

namespace heroroad {

LoopbackTransport::LoopbackTransport(LoopbackLink& link, int endpointIndex)
    : link_(link), index_(endpointIndex) {
    local_ = link_.addressOf(index_);
}

bool LoopbackTransport::send(const NetAddress& to, const std::uint8_t* data, std::size_t size) {
    if (!data || size == 0) { return false; }
    return link_.enqueue(index_, to, std::vector<std::uint8_t>(data, data + size));
}

bool LoopbackTransport::sendBroadcast(std::uint16_t port, const std::uint8_t* data, std::size_t size) {
    if (!data || size == 0) { return false; }
    (void)port; // 环回链路的广播总是投递给同链路的其它端点
    return link_.deliverBroadcast(index_, std::vector<std::uint8_t>(data, data + size)) > 0;
}

bool LoopbackTransport::receive(NetDatagram& out) {
    link_.pump();
    return link_.popInbox(index_, out);
}

void LoopbackTransport::advanceMs(int ms) {
    link_.advance(ms);
    link_.pump();
}

int LoopbackTransport::droppedCount() const { return link_.droppedCount(); }
int LoopbackTransport::deliveredCount() const { return link_.deliveredCount(); }

unsigned LoopbackLink::nextRandom() {
    // xorshift32:确定性、无平台依赖。
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    return random_;
}

bool LoopbackLink::shouldDrop() {
    if (lossPermille_ <= 0) { return false; }
    if (int(nextRandom() % 1000u) < lossPermille_) { ++dropped_; return true; }
    return false;
}

int LoopbackLink::arrivalDelay() {
    return latencyMs_ + (jitterMs_ > 0 ? int(nextRandom() % std::uint32_t(jitterMs_ + 1)) : 0);
}

int LoopbackLink::endpointOf(const NetAddress& address) const {
    for (int i = 0; i < endpointCount(); ++i) {
        if (addressOf(i) == address) { return i; }
    }
    return -1;
}

bool LoopbackLink::enqueue(int fromIndex, const NetAddress& to, const std::vector<std::uint8_t>& bytes) {
    const int target = endpointOf(to);
    if (target < 0) { return false; }
    // UDP 语义:被丢弃的数据报仍然算"发送成功",只是永远不会到达。
    if (shouldDrop()) { return true; }
    Packet packet;
    packet.to = target;
    packet.arriveMs = nowMs_ + arrivalDelay();
    packet.from = addressOf(fromIndex);
    packet.bytes = bytes;
    inFlight_.push_back(std::move(packet));
    return true;
}

int LoopbackLink::deliverBroadcast(int fromIndex, const std::vector<std::uint8_t>& bytes) {
    int queued = 0;
    for (int i = 0; i < endpointCount(); ++i) {
        if (i == fromIndex) { continue; }
        if (shouldDrop()) { continue; }
        Packet packet;
        packet.to = i;
        packet.arriveMs = nowMs_ + arrivalDelay();
        packet.from = addressOf(fromIndex);
        packet.bytes = bytes;
        inFlight_.push_back(std::move(packet));
        ++queued;
    }
    return queued;
}

bool LoopbackLink::popInbox(int endpointIndex, NetDatagram& out) {
    if (endpointIndex < 0 || endpointIndex >= endpointCount()) { return false; }
    auto& inbox = inboxes_[std::size_t(endpointIndex)];
    if (inbox.empty()) { return false; }
    out = std::move(inbox.front());
    inbox.pop_front();
    return true;
}

void LoopbackLink::pump() {
    auto it = inFlight_.begin();
    while (it != inFlight_.end()) {
        if (it->arriveMs <= nowMs_) {
            NetDatagram datagram;
            datagram.from = it->from;
            datagram.bytes = std::move(it->bytes);
            inboxes_[std::size_t(it->to)].push_back(std::move(datagram));
            ++delivered_;
            it = inFlight_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace heroroad
