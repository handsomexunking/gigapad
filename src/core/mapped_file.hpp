#pragma once
#include <windows.h>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace gp {
using Offset = std::uint64_t;
static_assert(sizeof(void*) == 8);
[[noreturn]] inline void winError(const char* operation, DWORD code = GetLastError()) {
    throw std::system_error(code, std::system_category(), operation);
}

class MappedFile {
    HANDLE file_ = INVALID_HANDLE_VALUE, mapping_ = nullptr;
    Offset size_ = 0;
public:
    MappedFile() = default;
    ~MappedFile() { close(); }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    void open(const wchar_t* path);
    void close() noexcept;
    Offset size() const { return size_; }
    BY_HANDLE_FILE_INFORMATION info() const;

    // One private window per reader. A returned span expires on the next call.
    class Window {
        const MappedFile& file_;
        const char* data_ = nullptr;
        Offset base_ = 0;
        static constexpr Offset block_ = 1ull<<20;
        size_t length_ = 0;
    public:
        explicit Window(const MappedFile& f) : file_(f) {}
        Window stream() const { return Window(file_); }
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;
        ~Window() { reset(); }
        void reset() noexcept;
        std::string_view at(Offset offset);
    };
};
}
