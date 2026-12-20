#include "mapped_file.hpp"
#include <algorithm>

namespace gp {
void MappedFile::open(const wchar_t* path) {
    if (file_ != INVALID_HANDLE_VALUE) throw std::logic_error("already open");
    file_ = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) winError("CreateFileW");
    try {
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file_, &size)) winError("GetFileSizeEx");
        size_ = size.QuadPart;
        if (size_) {
            mapping_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
            if (!mapping_) winError("CreateFileMappingW");
        }
    } catch (...) { close(); throw; }
}

BY_HANDLE_FILE_INFORMATION MappedFile::info() const {
    BY_HANDLE_FILE_INFORMATION i{};
    if (!GetFileInformationByHandle(file_, &i)) winError("GetFileInformationByHandle");
    return i;
}

void MappedFile::close() noexcept {
    if (mapping_) CloseHandle(mapping_);
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    mapping_ = nullptr;
    file_ = INVALID_HANDLE_VALUE;
    size_ = 0;
}

void MappedFile::Window::reset() noexcept {
    if (data_) UnmapViewOfFile(data_);
    data_ = nullptr;
    length_ = 0;
}

std::string_view MappedFile::Window::at(Offset p) {
    const Offset block = block_;
    if (p > file_.size_) throw std::out_of_range("file offset");
    if (p == file_.size_) return {};
    if (!data_ || p < base_ || p - base_ >= length_) {
        reset();
        base_ = p / block * block;
        length_ = std::min(block, file_.size_ - base_);
        data_ = static_cast<const char*>(MapViewOfFile(file_.mapping_, FILE_MAP_READ,
                        DWORD(base_ >> 32), DWORD(base_), length_));
        if (!data_) winError("MapViewOfFile");
    }
    auto delta = p - base_;
    return {data_ + delta, length_ - delta};
}
}
