#pragma once
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

// Copies machine state into or out of a block of bytes.
//
// Each component has one function, `void serialize(StateArchive& ar) { ar(a, b, c); }`, used for
// both saving and loading. With a single list of fields, the two directions can't fall out of step.
class StateArchive {
public:
    StateArchive() = default;                                        // for saving
    explicit StateArchive(const std::vector<uint8_t>& data) : in_(&data) {}  // for loading

    template <class... Fields>
    void operator()(Fields&... fields) { (field(fields), ...); }

    // Large memory such as CHR RAM. The size comes from the ROM, so it isn't stored.
    void bytes(std::vector<uint8_t>& v) { raw(v.data(), v.size()); }

    std::vector<uint8_t>& output() { return out_; }
    size_t position() const { return position_; }

private:
    template <class T>
    void field(T& value) {
        static_assert(std::is_trivially_copyable_v<T>, "serialize the parts of this type individually");
        raw(&value, sizeof(T));
    }

    void raw(void* data, size_t size) {
        if (in_) {
            if (position_ + size <= in_->size()) std::memcpy(data, in_->data() + position_, size);
        } else {
            const auto* p = static_cast<const uint8_t*>(data);
            out_.insert(out_.end(), p, p + size);
        }
        position_ += size;
    }

    const std::vector<uint8_t>* in_ = nullptr;
    std::vector<uint8_t> out_;
    size_t position_ = 0;
};
