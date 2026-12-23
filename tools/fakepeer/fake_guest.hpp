// One fake guest of st_fakepeer: a link session of its own (the net library's, not the mod's link.cpp, which is one end per
// process), so a process holds as many of them as a host takes. For the host's game it is a player in his world: it takes the host's
// save and says so, sends poses, joint frames (the host's own, sent back under this fake's character and place), a name and gear,
// and does what its script says. It writes nothing to disk and never touches a save.
//
// Threads: the transport's thread runs the session; Tick (the caller's thread, about 30 times a second) does everything else.
#pragma once
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "fake_rules.hpp"
#include "save_xfer.hpp"
#include "stcoop/link_protocol.hpp"
#include "stcoop/link_seal.hpp"
#include "stcoop/link_session.hpp"
#include "stcoop/udp_transport.hpp"

namespace st::fake {

class FakeGuest {
public:
    // Fake number `n` (1..7) of the options' `of`. `port`: his own UDP port, 0 any.
    FakeGuest(const Options& o, unsigned n, std::uint32_t host_addr, std::uint16_t host_port, std::uint16_t port, const char (&secret)[stcoop::link::kSecretChars]);
    ~FakeGuest() { Close(); }
    FakeGuest(const FakeGuest&) = delete;
    FakeGuest& operator=(const FakeGuest&) = delete;

    bool Start();                 // false: no socket
    void Tick(std::uint64_t now);
    void Do(const Action& a, std::uint64_t now);  // an action now
    void Leave();                 // says goodbye
    void Close();                 // the socket too

    bool Connected();
    bool InWorld() const { return in_world_; }  // the host's save is taken, and poses go out
    bool Playing() const { return in_world_ && placed_; }  // ... and he has a place in it
    std::string StatusLine(double seconds, std::uint64_t now);
    std::string Messages() const { return report_.Messages(); }
    const Report& report() const { return report_; }
    std::uint64_t poses_sent() const { return tx_poses_; }
    std::uint64_t joints_sent() const { return tx_joints_; }
    std::uint64_t fun_sent() const { return tx_fun_; }
    unsigned saves_loaded() const { return saves_loaded_; }
    std::uint64_t dropped() const { return dropped_; }
    unsigned number() const { return n_; }

private:
    struct In {
        unsigned ch;               // 0 a frame, 1..6 a reliable channel
        unsigned origin;           // a frame's player (0 the host)
        std::uint64_t ms;
        std::vector<std::uint8_t> b;
    };
    static bool SendTo(void* ctx, const stcoop::lab::Endpoint& to, const std::uint8_t* d, std::size_t n) noexcept;
    static bool Random(void*, std::uint8_t* out, std::size_t n) noexcept;
    static void OnDatagram(void* ctx, const std::uint8_t* d, std::size_t n, const stcoop::lab::Endpoint& from) noexcept;
    static void OnIdle(void* ctx) noexcept;
    void Datagram(const std::uint8_t* d, std::size_t n, const stcoop::lab::Endpoint& from);
    void Idle();
    void Begin();                  // the session from its start (lock_ held)
    void Push(In&& in);            // lock_ held

    bool SendFrames(const std::vector<std::vector<std::uint8_t>>& frames);  // in one datagram
    bool SendReliable(unsigned ch, const std::uint8_t* d, std::size_t n);
    void Take(const In& in, std::uint64_t now);
    void TakeSave(const In& in, std::uint64_t now);
    void SaveTick(std::uint64_t now);
    void PoseTick(std::uint64_t now);
    void FunTick(std::uint64_t now);
    bool WorldHello(std::uint64_t now);
    void Say(const char* fmt, ...);

    Options o_;
    unsigned n_;
    stcoop::lab::Endpoint host_;
    std::uint16_t port_;
    char secret_[stcoop::link::kSecretChars];

    // the session (lock_)
    std::unique_ptr<stcoop::lab::UdpTransport> sock_;
    SRWLOCK lock_ = SRWLOCK_INIT;
    stcoop::link::Session s_{};
    stcoop::link::ReliableSender tx_[stcoop::link::kReliableChannels];
    stcoop::link::ReliableReceiver rx_[stcoop::link::kReliableChannels];
    stcoop::link::ChannelSeal seal_;
    std::uint8_t body_[stcoop::link::kLinkMaxBody];
    bool on_ = false;
    std::uint32_t session_no_ = 0;  // moves with every link session
    std::string trouble_;           // the newest refusal
    std::vector<In> in_;
    std::uint64_t dropped_ = 0;

    // his game (Tick's thread)
    std::uint32_t seen_session_ = 0;
    std::uint64_t t0_ = 0, session_ms_ = 0;
    std::string name_;
    std::uint8_t body_id_ = 0;
    Report report_;
    std::uint64_t report_ms_ = 0;
    // the host as seen
    bool have_host_ = false;
    wire::Pose host_pose_;
    bool have_joints_ = false;
    wire::JointFrame host_joints_;
    Trail trail_;
    // his save
    stx::MemoryPartStore store_;
    stx::Receiver save_{store_};
    bool saw_host_state_ = false;
    std::uint64_t load_done_ms_ = 0, next_gstate_ms_ = 0, next_version_ms_ = 0;
    stx::GuestPhase told_phase_ = stx::GuestPhase::waiting;
    std::uint32_t told_load_ = 0;
    stx::GameVersion version_;
    unsigned saves_loaded_ = 0;
    // his body
    bool in_world_ = false, placed_ = false;
    std::uint64_t world_ms_ = 0, hide_until_ = 0, next_name_ms_ = 0, next_hidden_ms_ = 0;
    std::uint32_t seq_ = 0, gear_seq_ = 0;
    Place at_;
    std::uint64_t tx_poses_ = 0, tx_joints_ = 0, tx_fun_ = 0, last_line_poses_ = 0, last_line_joints_ = 0;
    std::vector<std::vector<std::uint8_t>> gear_out_;
    // his script
    std::size_t script_at_ = 0;
    std::uint16_t scn_seq_ = 0, req_n_ = 0;
    std::uint32_t nonce_ = 0, sws_seq_ = 0, spend_seq_ = 0, hit_seq_ = 0, scb_seq_ = 0, guids_fp_ = 0, host_world_ = 0;
    bool said_hello_ = false, said_world_hello_ = false;
    FunRule rule_;
    bool have_rule_ = false;
    std::uint16_t fun_seq_ = 0, event_id_ = 0;
    double next_fun_ms_ = 0;
    FunEvent event_;
    std::uint64_t event_until_ = 0;
};

}  // namespace st::fake
