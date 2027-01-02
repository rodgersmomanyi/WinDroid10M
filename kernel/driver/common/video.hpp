// Between the phone's decoder and encoder of videos and Windows': what ours for Media Foundation (driver/video) ask the kernel
// (src/nt/video.cpp), and the memory with the coded pieces and the pictures. The app does the work (Films.kt, Recordings.kt,
// crates/w10m-camera/src/films.rs), or in tests the session's host only pretends to.
//
// A film has a seat. Windows' side puts pieces into the seat's ring, each a whole coded picture with its head, and the app
// takes them out in turn. The pictures go the other way, each into the next place, and wait there until Windows has taken
// them: none is lost. When Windows jumps in the film it begins a new epoch, and what is of an earlier one is thrown away by
// both. Programs can only read the memory; the kernel writes for them.
//
// A film that is being made has a seat as well (Job::Encode), and there everything goes the other way: Windows' side puts the
// pictures into the places, and the app the pieces into the ring. So `fed` and `eaten` count pictures then, and `given` and
// `taken` the bytes of the ring.
#pragma once
#include <stdint.h>

#include <atomic>

namespace video {

constexpr uint32_t kMagic = 0x44495650;  // "PVID"
constexpr uint32_t kVersion = 2;
constexpr uint32_t kSeats = 8;               // films at a time, small pictures of them in a list included
constexpr uint32_t kSeat = 64u << 20;        // bytes for each; what is not used takes no memory
constexpr uint32_t kSeatsAt = 4096;
constexpr uint32_t kSize = kSeatsAt + kSeats * kSeat;
// In a seat:
constexpr uint32_t kRingAt = 4096;
constexpr uint32_t kRing = 4u << 20;
constexpr uint32_t kPicturesAt = kRingAt + kRing;
constexpr uint32_t kPlaces = 4;
constexpr uint32_t kMostPlace = 14u << 20;   // 4096 x 2304 in NV12 fits
constexpr uint32_t kMostSide = 4096;
static_assert(kPicturesAt + kPlaces * kMostPlace <= kSeat);

enum class State : uint32_t {
    None,    // the app has not begun yet
    Runs,
    Failed,  // the phone cannot do it
};
enum class Job : uint32_t { Decode, Encode };
struct Order {  // what is to be done, and for Encode how; 0: as the phone likes it
    Job job;
    uint32_t bits;            // a second
    uint32_t rate, per;       // pictures: `rate` in `per` seconds
    uint32_t gap;             // pictures from one that a film can begin at to the next
    uint32_t profile;         // of H.264, as profile_idc has it
    uint32_t matrix;          // of the colours: 1 for BT.709, 2 for BT.601, as MFVideoTransferMatrix has it
    uint32_t reserved;
};
struct Picture {
    uint64_t time;  // of the piece that it comes from, 100 ns with a sign, cut to whole microseconds
    uint32_t width, height;  // NV12 in the limited range, rows without gaps; 0: no picture, but the end that was asked for
    uint32_t epoch;
    uint32_t key;            // Encode: a film is to be able to begin at this one
    uint32_t reserved[2];
};
struct Seat {
    // Windows' side
    std::atomic<uint32_t> film;  // the number of the film that has the seat; 0: none
    uint32_t width, height;      // as the file says
    uint32_t place;              // bytes for each picture
    std::atomic<uint32_t> pid;
    std::atomic<uint32_t> epoch;
    std::atomic<uint32_t> turn;  // a futex: there is something for the app
    std::atomic<uint32_t> small;  // 1: pictures of half the width and height are enough
    std::atomic<uint64_t> fed;    // bytes that have been put into the ring
    std::atomic<uint64_t> taken;  // the number of the last picture that Windows does not need any more
    // The app's
    alignas(64) std::atomic<uint32_t> serves;  // the film that it works for; the seat is free again when this is 0 as well
    std::atomic<State> state;
    std::atomic<uint32_t> back;   // a futex: there is something for Windows
    uint32_t reserved2;
    std::atomic<uint64_t> eaten;  // bytes that have been taken out of the ring
    std::atomic<uint64_t> given;  // the number of the last picture, from 1 on; number n is in n % kPlaces
    alignas(64) Picture pictures[kPlaces];
    Order order;  // Windows' side, with width and height
};
struct Shared {
    uint32_t magic, version, seats, seat;  // set by the kernel, once
    std::atomic<uint32_t> last;  // the number of the last film
    std::atomic<uint32_t> turn;  // a futex for the app: a film has got a seat
};
static_assert(sizeof(Seat) <= kRingAt && sizeof(Picture) == 32 && sizeof(Order) == 32 && std::atomic<uint64_t>::is_always_lock_free);

enum class Kind : uint32_t {
    Head,  // the parameter sets that stand before the first picture
    Data,
    End,   // no more will come: all pictures that are still held back are wanted; or, from the encoder, they have all come
    Key,   // from the encoder: as Data, and a film can begin at it
};
struct Piece {  // the head of each in the ring, in multiples of 8 bytes
    uint32_t bytes;
    Kind kind;
    uint32_t epoch, reserved;
    uint64_t time;
};
static_assert(sizeof(Piece) == 24);

// ---- the device \Device\PntVideo -----------------------------------------------------------------

struct Wish {
    uint32_t width, height;
    Order order;
};
struct Film {
    uint64_t memory;  // where it is for the caller: a Seat
    uint32_t film;
    uint32_t gpu;  // 1: the program draws with the phone's GPU, 0: with the processor
};
struct Feed {
    uint64_t data, time;
    uint32_t bytes;
    Kind kind;
};

struct Shot {
    uint64_t data, time;  // no data: the end, all pieces that are still to come are wanted
    int32_t pitch;        // from one row to the next; the colours stand behind the last row
    uint32_t key;
};

constexpr uint32_t code(uint32_t n) { return 0x00220000 | (0x8C0 + n) << 2; }
constexpr uint32_t kStart = code(0);  // Wish -> Film; fails when all seats are taken
constexpr uint32_t kFeed = code(1);   // Feed; fails with ERROR_BUSY while the ring has no room for it
constexpr uint32_t kWait = code(2);   // {uint32_t the last `back` seen}: returns when it is another one, after 100 ms at the latest
constexpr uint32_t kTake = code(3);   // {uint64_t the number of a picture, or the bytes of the ring}: it, and those before it, are not needed any more
constexpr uint32_t kFlush = code(4);  // a new epoch
constexpr uint32_t kStop = code(5);
constexpr uint32_t kSmall = code(6);  // from now on the pictures are to be small, until the film ends
constexpr uint32_t kShot = code(7);   // Shot, for Encode; fails with ERROR_BUSY while no place is free

}  // namespace video
