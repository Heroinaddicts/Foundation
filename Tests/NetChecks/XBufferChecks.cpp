#include "XBuffer.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {
    using FoundationUtils::XBuffer;

    void Check(bool ok, const char* message) {
        if (!ok) {
            std::fprintf(stderr, "XBufferChecks failed: %s\n", message);
            std::exit(1);
        }
    }

    void CheckRead() {
        XBuffer buffer(0, 3);
        Check(!buffer.Read([](const void*, int) -> int { std::abort(); }), "empty read");
        buffer.Write("abc", 3, __FILE__, __LINE__);
        const char* first = buffer.GetData();
        Check(!buffer.Read([&](const void* data, int size) {
            Check(data == first && size == 3, "read must borrow the original bytes");
            return 0;
        }), "incomplete frame");
        buffer.Write(nullptr, 0, __FILE__, __LINE__);
        Check(buffer.GetData() == first && buffer.GetDataSize() == 3, "zero-length write changed state");
        try {
            buffer.Read([](const void*, int) -> int { throw 1; });
            Check(false, "exception swallowed");
        } catch (int) {}
        // A recursive lock would mask a leaked acquisition on the same thread.
        std::thread writer([&] {
            Check(buffer.ReserveWrite(5) != nullptr, "callback exception left the buffer locked");
            buffer.CommitWrite(0);
        });
        writer.join();
        buffer.Write("defgh", 5, __FILE__, __LINE__);
        Check(buffer.Read([](const void* data, int size) {
            Check(size == 8 && !std::memcmp(data, "abcdefgh", 8), "growth lost incomplete frame");
            return 2;
        }), "partial read");
        buffer.ReadOut(1);
        Check(buffer.GetDataSize() == 5 && !std::memcmp(buffer.GetData(), "defgh", 5), "read offset");
        buffer.Clear();
        buffer.Write("z", 1, __FILE__, __LINE__);
        Check(buffer.GetDataSize() == 1 && *buffer.GetData() == 'z', "reuse after clear");
    }

    // A writer with spare tail space must finish before the callback returns.
    void CheckAppendDuringRead() {
        XBuffer buffer(8, 4);
        buffer.Write("abc", 3, __FILE__, __LINE__);
        Check(buffer.Read([&](const void* data, int size) {
            std::thread writer([&] { buffer.Write("def", 3, __FILE__, __LINE__); });
            writer.join();
            Check(size == 3 && !std::memcmp(data, "abc", 3), "borrowed span changed");
            Check(buffer.GetDataSize() == 6, "append not published");
            return 1;
        }), "append during read");
        Check(buffer.GetDataSize() == 5 && !std::memcmp(buffer.GetData(), "bcdef", 5), "append lost");
    }

    void CheckDirectInput() {
        XBuffer buffer(8, 4);
        char* tail = buffer.ReserveWrite(8);
        Check(tail != nullptr, "reserve initial input");
        std::memcpy(tail, "abcdef", 6);
        Check(!buffer.GetDataSize(), "uncommitted input visible");
        buffer.CommitWrite(6);
        Check(buffer.Read([&](const void* data, int size) {
            Check(data == tail && size == 6, "input copied or over-published");
            std::thread writer([&] {
                Check(!buffer.ReserveWrite(3), "moved live input during callback");
                auto* room = buffer.ReserveWrite(2);
                Check(room == tail + 6, "tail blocked during callback");
                std::memcpy(room, "gh", 2);
                buffer.CommitWrite(2);
            });
            writer.join();
            return 3;
        }), "direct input callback");
        auto* room = buffer.ReserveWrite(3);
        Check(room == tail + 5, "prefix was not reclaimed");
        buffer.CommitWrite(0);
        room = buffer.ReserveWrite(9);
        Check(room != nullptr, "growth after cancellation");
        std::memcpy(room, "ij", 2);
        buffer.CommitWrite(2);
        Check(buffer.GetDataSize() == 7 && !std::memcmp(buffer.GetData(), "defghij", 7), "partial completion");
        room = buffer.ReserveWrite(1024);
        buffer.Trim(8);
        *room = 'k';
        buffer.CommitWrite(1);
        Check(buffer.Read([&](const void* data, int size) {
            std::thread writer([&] { buffer.Trim(8); });
            writer.join();
            Check(size == 8 && !std::memcmp(data, "defghijk", 8), "trim moved a live callback");
            return 6;
        }), "read after oversized input");
        buffer.Trim(8);
        Check(buffer.GetDataSize() == 2 && !std::memcmp(buffer.GetData(), "jk", 2), "trim lost the unread suffix");
        room = buffer.ReserveWrite(1024);
        buffer.CommitWrite(0);
        buffer.Clear();
        buffer.Trim(8);
        Check(!buffer.GetData(), "empty oversized storage retained");
        buffer.Write("z", 1, __FILE__, __LINE__);
        Check(buffer.GetDataSize() == 1 && *buffer.GetData() == 'z', "reuse after trim");
    }

    void CheckGrowthLimit() {
        XBuffer buffer(8, 1);
        buffer.Write("12345678", 8, __FILE__, __LINE__);
        auto* tail = buffer.ReserveWriteGrowing(1, 12);
        Check(tail != nullptr, "bounded growth failed");
        *tail = '9';
        buffer.CommitWrite(1);
        const auto base = reinterpret_cast<std::uintptr_t>(buffer.GetData());
        buffer.Write("abc", 3, __FILE__, __LINE__);
        Check(reinterpret_cast<std::uintptr_t>(buffer.GetData()) == base, "missing growth headroom");
        tail = buffer.ReserveWriteGrowing(1, 12);
        Check(tail && reinterpret_cast<std::uintptr_t>(buffer.GetData()) != base,
              "growth exceeded its hint or blocked a larger append");
        *tail = 'd';
        buffer.CommitWrite(1);
        Check(buffer.GetDataSize() == 13 && !std::memcmp(buffer.GetData(), "123456789abcd", 13),
              "growth published the wrong span");
    }

    // The prefix makes the tail too short. Either compact in place or grow,
    // racing exactly one read against exactly one write on each fresh buffer.
    void CheckRelocation(int prefix) {
        constexpr int retained = 8192, add = 4096, consume = 1024, rounds = 3000;
        std::array<unsigned char, retained + add> bytes;
        for (int i = 0; i < retained + add; ++i) bytes[i] = static_cast<unsigned char>(i * 37 + i / 257);
        XBuffer* current = nullptr;
        std::atomic<int> phase{0};
        auto wait = [&](int value) {
            for (unsigned i = 0; phase.load(std::memory_order_acquire) != value; ++i)
                if (i >= 1024) std::this_thread::yield();
        };
        std::thread writer([&] {
            for (int i = 0; i < rounds; ++i) {
                XBuffer buffer(prefix + retained, add);
                buffer.Write(bytes.data() + 17, prefix, __FILE__, __LINE__);
                buffer.Write(bytes.data(), retained, __FILE__, __LINE__);
                current = &buffer;
                phase.store(1, std::memory_order_release);
                wait(2);
                buffer.Write(bytes.data() + retained, add, __FILE__, __LINE__);
                phase.store(3, std::memory_order_release);
                wait(0);
            }
        });
        for (int i = 0; i < rounds; ++i) {
            wait(1);
            XBuffer& buffer = *current;
            buffer.ReadOut(prefix);
            int calls = 0;
            phase.store(2, std::memory_order_release);
            Check(buffer.Read([&](const void* data, int size) {
                Check(++calls == 1, "callback repeated");
                Check(size == retained || size == retained + add, "partial publication");
                Check(!std::memcmp(data, bytes.data(), size), "span corrupted during relocation");
                return consume;
            }), "missing read");
            wait(3);
            constexpr int left = retained + add - consume;
            Check(buffer.GetDataSize() == left && !std::memcmp(buffer.GetData(), bytes.data() + consume, left),
                  "wrong remaining bytes");
            phase.store(0, std::memory_order_release);
        }
        writer.join();
    }
}

int main() {
    CheckRead();
    CheckAppendDuringRead();
    CheckDirectInput();
    CheckGrowthLimit();
    CheckRelocation(4096);
    CheckRelocation(1024);
    std::puts("XBufferChecks passed");
}
