#include "core/logring.hpp"

namespace core::logring {

void Ring::drop_oldest()
{
    while (used_ > 0) {
        const char c = mem_[head_];
        head_ = (head_ + 1) % size_;
        used_--;
        if (c == '\n') break;
    }
    first_++;
}

void Ring::store()
{
    const size_t need = line_len_ + 1;
    while (used_ + need > size_) drop_oldest();
    size_t at = (head_ + used_) % size_;
    for (size_t i = 0; i < need; i++) {
        mem_[at] = i < line_len_ ? line_[i] : '\n';
        at = (at + 1) % size_;
    }
    used_ += need;
    next_++;
    line_len_ = 0;
}

void Ring::write(const char *text, size_t len)
{
    if (size_ < 2 * kMaxLine) return;
    for (size_t i = 0; i < len; i++) {
        const char c = text[i];
        if (escape_ == 1) {
            escape_ = c == '[' ? 2 : 0;
            continue;
        }
        if (escape_ == 2) {
            if (c >= 0x40 && c <= 0x7E) escape_ = 0;   // the final byte of the sequence
            continue;
        }
        if (c == 0x1B) {
            escape_ = 1;
        } else if (c == '\n') {
            if (line_len_ > 0) store();
        } else if (c != '\r' && c != '\0' && line_len_ < kMaxLine) {
            line_[line_len_++] = static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        }
    }
}

uint32_t Ring::read(uint32_t since, std::string &out, size_t max) const
{
    if (since >= next_) return next_;
    uint32_t n = first_;
    size_t at = head_, left = used_;
    const size_t start = out.size();
    bool any = false;
    while (left > 0) {
        size_t len = 0;   // length of this line including '\n'
        while (mem_[(at + len) % size_] != '\n') len++;
        len++;
        if (n >= since) {
            if (any && out.size() - start + len > max) return n;
            for (size_t i = 0; i < len; i++) out.push_back(mem_[(at + i) % size_]);
            any = true;
        }
        at = (at + len) % size_;
        left -= len;
        n++;
    }
    return n;
}

}  // namespace core::logring
