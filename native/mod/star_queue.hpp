// More than two players: the message queues a host keeps for each further guest (link.cpp's star, guest slots 1 and up). Plain
// containers: no Windows, no locks (link.cpp's), unit-tested in tests/players_rules_tests.cpp.
//
// Why each further guest has queues of her own instead of a place in the first guest's:
//   * a new link session of one guest clears that guest's messages and nobody else's (they were acknowledged: nobody would send
//     them again);
//   * the first guest's per-kind queues drop their oldest message when full: another guest's burst must not push hers out;
//   * the two-player path keeps its queues exactly as they were.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::star {

inline constexpr std::size_t kReliableMax = 1024;  // link_protocol.hpp kMaxReliableMessage
inline constexpr std::size_t kFrameMax = 1200;     // one frame: at most a datagram

// "SCB1" and friends as a number, the first byte lowest; 0 for a message too short to have one.
constexpr std::uint32_t Magic(char a, char b, char c, char d) noexcept {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(a)) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 16) | (static_cast<std::uint32_t>(static_cast<unsigned char>(d)) << 24);
}
inline std::uint32_t MagicOf(const std::uint8_t* d, std::size_t n) noexcept {
    return d && n >= 4 ? Magic(static_cast<char>(d[0]), static_cast<char>(d[1]), static_cast<char>(d[2]), static_cast<char>(d[3])) : 0u;
}

// The reliable channels a further guest shares with the game modules: 1 world, 3 vehicles, 6 combat and story. (2 speech and 5
// assets are the first guest's, 4 the save transfer has its own queue.)
inline constexpr unsigned kChannels = 3;
inline int ChannelIndex(unsigned channel) noexcept { return channel == 1 ? 0 : channel == 3 ? 1 : channel == 6 ? 2 : -1; }
inline constexpr unsigned kChannelOf[kChannels] = {1, 3, 6};

// ---------------------------------------------------------------- received messages
// A list in arrival order that gives out the oldest message of one kind: every kind keeps its own order, and one nobody reads
// does not stand in the way of the others.
template <unsigned N, std::size_t Bytes>
class MsgList {
public:
    MsgList() noexcept { Clear(); }
    void Clear() noexcept {
        for (unsigned i = 0; i < N; ++i) order_[i] = static_cast<std::uint16_t>(i);
        count_ = 0;
        std::memset(per_channel_, 0, sizeof(per_channel_));
    }
    unsigned size() const noexcept { return count_; }
    unsigned size(unsigned channel) const noexcept { return channel < kTags ? per_channel_[channel] : 0; }
    bool Push(unsigned channel, std::uint32_t generation, std::uint64_t now, const std::uint8_t* d, std::size_t n) noexcept {
        if (count_ >= N || channel >= kTags || !d || !n || n > Bytes) return false;
        Msg& m = m_[order_[count_++]];
        std::memcpy(m.bytes, d, n);
        m.size = static_cast<std::uint16_t>(n);
        m.channel = static_cast<std::uint8_t>(channel);
        m.generation = generation;
        m.ms = now;
        ++per_channel_[channel];
        return true;
    }
    // The oldest message of `channel` with this magic (0: any). One larger than the caller's buffer is dropped, never left to block
    // the ones behind it (`oversize`, may be null, counts them).
    bool Pop(unsigned channel, std::uint32_t magic, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation,
             unsigned* oversize = nullptr) noexcept {
        if (!out || !this->size(channel)) return false;
        for (unsigned i = 0; i < count_;) {
            const Msg& m = m_[order_[i]];
            if (m.channel != channel || (magic && MagicOf(m.bytes, m.size) != magic)) {
                ++i;
                continue;
            }
            if (m.size > cap) {
                Remove(i);
                if (oversize) ++*oversize;
                continue;
            }
            std::memcpy(out, m.bytes, m.size);
            size = m.size;
            generation = m.generation;
            Remove(i);
            return true;
        }
        return false;
    }
    void DropOldest() noexcept {
        if (count_) Remove(0);
    }
    // Drops the oldest message of `channel` that is not a `keep` and has waited for `age_ms`: a kind no module reads here (its
    // feature is off) must not hold up the channel for good.
    bool DropAged(unsigned channel, std::uint32_t keep, std::uint64_t now, std::uint64_t age_ms) noexcept {
        for (unsigned i = 0; i < count_; ++i) {
            const Msg& m = m_[order_[i]];
            if (m.channel != channel || MagicOf(m.bytes, m.size) == keep) continue;
            if (now < m.ms + age_ms) return false;  // in arrival order: the others are younger
            Remove(i);
            return true;
        }
        return false;
    }

private:
    static constexpr unsigned kTags = 8;
    struct Msg {
        std::uint64_t ms;
        std::uint32_t generation;
        std::uint16_t size;
        std::uint8_t channel;
        std::uint8_t bytes[Bytes];
    };
    void Remove(unsigned i) noexcept {
        const std::uint16_t at = order_[i];
        --per_channel_[m_[at].channel];
        std::memmove(order_ + i, order_ + i + 1, (count_ - i - 1) * sizeof(order_[0]));
        order_[--count_] = at;
    }
    Msg m_[N];
    std::uint16_t order_[N];  // [0..count_) the messages, oldest first; the rest: free places
    unsigned count_ = 0;
    unsigned per_channel_[kTags];
};

// Everything of one further guest that waits for the game's modules. A reliable message is acknowledged once it is taken from the
// channel, so it is only taken while HasRoom says so (the rest waits in the channel, whose window slows her sender) and is then
// never dropped, except a kind nobody reads (kUnreadMs). Frames are unreliable: when full, the oldest goes.
class InFifo {
public:
    static constexpr unsigned kCap[kChannels] = {48, 48, 64};
    static constexpr unsigned kFrames = 16;
    static constexpr std::uint64_t kUnreadMs = 10000;

    void Clear() noexcept {
        reliable_.Clear();
        frames_.Clear();
    }
    bool HasRoom(unsigned channel, std::uint64_t now) noexcept {
        const int c = ChannelIndex(channel);
        if (c < 0) return false;
        if (reliable_.size(channel) < kCap[c]) return true;
        // SCB1 (hits on the shared enemies) is never given up; channels 1 and 3 carry one kind each, read by one module.
        if (channel != 6 || !reliable_.DropAged(channel, Magic('S', 'C', 'B', '1'), now, kUnreadMs)) return false;
        ++expired_;
        return true;
    }
    bool Push(unsigned channel, std::uint32_t generation, std::uint64_t now, const std::uint8_t* d, std::size_t n) noexcept {
        const int c = ChannelIndex(channel);
        return c >= 0 && reliable_.size(channel) < kCap[c] && reliable_.Push(channel, generation, now, d, n);
    }
    bool Pop(unsigned channel, std::uint32_t magic, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
        return reliable_.Pop(channel, magic, out, cap, size, generation, &expired_);
    }
    void PushFrame(std::uint32_t generation, std::uint64_t now, const std::uint8_t* d, std::size_t n) noexcept {
        if (frames_.size() >= kFrames) frames_.DropOldest();
        frames_.Push(0, generation, now, d, n);
    }
    bool PopFrame(std::uint32_t magic, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
        return frames_.Pop(0, magic, out, cap, size, generation, &expired_);
    }
    unsigned expired() const noexcept { return expired_; }  // reliable messages given up (unread kinds, oversized ones)

private:
    MsgList<kCap[0] + kCap[1] + kCap[2], kReliableMax> reliable_;
    MsgList<kFrames, kFrameMax> frames_;
    unsigned expired_ = 0;
};

// ---------------------------------------------------------------- messages to send
// One further guest's messages that found her channel's window (32 unacknowledged) full, per channel, oldest first. The window
// is refilled from here on every tick, so a guest on a slower line than the first one falls behind instead of losing messages.
class OutFifo {
public:
    static constexpr unsigned kCap = 256;
    void Clear() noexcept {
        for (Ring& r : r_) r.head = r.count = 0;
    }
    unsigned size(unsigned channel) const noexcept {
        const int c = ChannelIndex(channel);
        return c < 0 ? 0 : r_[c].count;
    }
    bool Push(unsigned channel, const void* d, std::size_t n) noexcept {
        const int c = ChannelIndex(channel);
        if (c < 0 || !d || !n || n > kReliableMax || r_[c].count >= kCap) return false;
        Msg& m = r_[c].q[(r_[c].head + r_[c].count++) % kCap];
        std::memcpy(m.bytes, d, n);
        m.size = static_cast<std::uint16_t>(n);
        return true;
    }
    bool Front(unsigned channel, const std::uint8_t*& d, std::size_t& n) const noexcept {
        const int c = ChannelIndex(channel);
        if (c < 0 || !r_[c].count) return false;
        const Msg& m = r_[c].q[r_[c].head];
        d = m.bytes;
        n = m.size;
        return true;
    }
    void PopFront(unsigned channel) noexcept {
        const int c = ChannelIndex(channel);
        if (c < 0 || !r_[c].count) return;
        r_[c].head = (r_[c].head + 1) % kCap;
        --r_[c].count;
    }

private:
    struct Msg {
        std::uint16_t size;
        std::uint8_t bytes[kReliableMax];
    };
    struct Ring {
        Msg q[kCap];
        unsigned head = 0, count = 0;
    };
    Ring r_[kChannels];
};

}  // namespace st::star
