#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// How the PC and its paired phone talk (docs/android-design.md), and how the phone opens the password copies. Only
// Monocypher and the standard library: the same file is compiled into ClipItTo and into the Android app.
//
// Both sides hold a 32-byte key: from the pairing code, or the one the PC gave the phone while pairing. A connection is
//   phone -> PC   hello   "CIL1" | ephemeral X25519 key | keyed hash
//   PC -> phone   answer  ephemeral X25519 key | keyed hash
//   phone -> PC   one sealed request, then PC -> phone one sealed reply (Channel)
// The keys of a connection come from both ephemeral keys and the shared key, so what was sent earlier stays unreadable to
// someone who gets hold of the shared key later.
namespace clipitto::phonelink {

using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;
using View = std::span<const Byte>;
using Key = std::array<Byte, 32>;

inline constexpr std::size_t kHelloSize = 4 + 32 + 32;
inline constexpr std::size_t kAnswerSize = 32 + 32;
inline constexpr std::size_t kSealOverhead = 16;
inline constexpr std::size_t kNonceSize = 16;
inline constexpr std::size_t kFindSize = 4 + kNonceSize + 16; // a datagram "where is my PC?"
inline constexpr std::size_t kHereSize = 4 + 16; // and its answer

void wipe(std::span<Byte> secret);

// The key both sides make from the secret in the QR code.
Key pairingKey(View secret);

// The sealed messages of one connection. Each direction has its own key, and a counter as the nonce: a message that was
// changed, repeated or left out does not open.
class Channel {
public:
    Channel(const Key& send, const Key& receive) : m_send(send), m_receive(receive) {}
    ~Channel();
    Channel(const Channel&) = default;
    Channel& operator=(const Channel&) = default;

    Bytes seal(View plain);
    std::optional<Bytes> open(View sealed);

private:
    Key m_send;
    Key m_receive;
    std::uint64_t m_sent = 0;
    std::uint64_t m_received = 0;
};

// `ephemeral`: 32 random bytes, used for one connection only.
Bytes hello(const Key& shared, const Key& ephemeral);
bool helloIsFrom(View hello, const Key& shared); // whether the sender holds `shared`
struct Accepted {
    Bytes answer;
    Channel channel;
};
std::optional<Accepted> accept(View hello, const Key& shared, const Key& ephemeral); // the PC
std::optional<Channel> finish(View answer, const Key& shared, const Key& ephemeral); // the phone

// Finding the PC when its address has changed: only a holder of the key can ask, and only the PC can answer.
Bytes findMessage(const Key& shared, View nonce);
std::optional<Bytes> hereMessage(View find, const Key& shared); // nullopt: not from a holder of `shared`
bool isHere(View here, const Key& shared, View nonce);

// The phone's side of PasswordVault (same formats; tst_phonelink checks one against the other).
// The vault's secret key, from the master password. Slow (Argon2id). nullopt: wrong password, or no memory.
std::optional<Key> unwrapVault(View password, View salt, std::uint32_t blocks, std::uint32_t passes, View wrapped);
std::optional<Bytes> openSealed(const Key& secret, View sealed);
Key publicKeyOf(const Key& secret);

} // namespace clipitto::phonelink
