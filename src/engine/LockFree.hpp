#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace melovio::engine {

/// Wait-free Single-Producer Single-Consumer (SPSC) ring buffer.
/// Capacity must be a power of two >= 2. Safe for strict real-time audio threads.
template <typename T, std::size_t Capacity>
class SpscRingBuffer {
    static_assert((Capacity >= 2u) && ((Capacity & (Capacity - 1u)) == 0u),
                  "SpscRingBuffer Capacity must be a power of two >= 2");
    static_assert(std::is_trivially_copyable_v<T>,
                  "SpscRingBuffer element type T must be trivially copyable");

public:
    bool push(const T& item) noexcept {
        const std::size_t w = write_idx_.load(std::memory_order_relaxed);
        const std::size_t next = (w + 1u) & kMask;
        if (next == read_idx_.load(std::memory_order_acquire)) {
            return false; // full
        }
        buffer_[w] = item;
        write_idx_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(T& out) noexcept {
        const std::size_t r = read_idx_.load(std::memory_order_relaxed);
        if (r == write_idx_.load(std::memory_order_acquire)) {
            return false; // empty
        }
        out = buffer_[r];
        read_idx_.store((r + 1u) & kMask, std::memory_order_release);
        return true;
    }

    std::size_t pushBulk(const T* data, std::size_t count) noexcept {
        std::size_t pushed = 0u;
        for (std::size_t i = 0u; i < count; ++i) {
            if (!push(data[i])) break;
            ++pushed;
        }
        return pushed;
    }

    std::size_t popBulk(T* out, std::size_t maxCount) noexcept {
        std::size_t popped = 0u;
        for (std::size_t i = 0u; i < maxCount; ++i) {
            if (!pop(out[i])) break;
            ++popped;
        }
        return popped;
    }

    void clear() noexcept {
        read_idx_.store(write_idx_.load(std::memory_order_acquire), std::memory_order_release);
    }

    std::size_t approxAvailable() const noexcept {
        const std::size_t w = write_idx_.load(std::memory_order_acquire);
        const std::size_t r = read_idx_.load(std::memory_order_acquire);
        return (w - r) & kMask;
    }

private:
    static constexpr std::size_t kMask = Capacity - 1u;

    alignas(64) std::atomic<std::size_t> write_idx_{0u};
    alignas(64) std::atomic<std::size_t> read_idx_{0u};
    std::array<T, Capacity> buffer_{};
};

} // namespace melovio::engine
