#pragma once

// The part of ArduinoJson 7's reading interface that lib/Desk of
// xteink-pokemon-game uses (JsonDocument, deserializeJson, operator[],
// isNull, size, as<T>, iteration), over a small parser of our own
// (json_lite.cc), so those files come over unchanged.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace json_lite {

struct Node {
    enum class Type : uint8_t { kNull, kBool, kNumber, kString, kArray, kObject };
    Type type = Type::kNull;
    bool boolean = false;
    double number = 0;
    std::string text;
    std::vector<std::string> keys; // objects: keys[i] names items[i]
    std::vector<Node> items;       // array elements or object values
};

/** Parse `length` bytes of JSON into `out`; false on a syntax error. */
bool Parse(const char* json, size_t length, Node* out);

} // namespace json_lite

class JsonVariantConst {
public:
    JsonVariantConst(const json_lite::Node* n = nullptr) : n_(n) {}

    JsonVariantConst operator[](const char* key) const {
        if (n_ == nullptr || n_->type != json_lite::Node::Type::kObject) return {};
        for (size_t i = 0; i < n_->keys.size(); ++i) {
            if (n_->keys[i] == key) return &n_->items[i];
        }
        return {};
    }
    JsonVariantConst operator[](int index) const {
        if (n_ == nullptr || n_->type != json_lite::Node::Type::kArray || index < 0 ||
            static_cast<size_t>(index) >= n_->items.size()) {
            return {};
        }
        return &n_->items[index];
    }
    bool isNull() const { return n_ == nullptr || n_->type == json_lite::Node::Type::kNull; }
    size_t size() const { return n_ && (n_->type == json_lite::Node::Type::kArray || n_->type == json_lite::Node::Type::kObject) ? n_->items.size() : 0; }

    template <typename T>
    T as() const;

    class Iterator {
    public:
        Iterator(const json_lite::Node* p) : p_(p) {}
        JsonVariantConst operator*() const { return p_; }
        Iterator& operator++() {
            ++p_;
            return *this;
        }
        bool operator!=(const Iterator& o) const { return p_ != o.p_; }

    private:
        const json_lite::Node* p_;
    };
    Iterator begin() const { return Iterator(size() ? n_->items.data() : nullptr); }
    Iterator end() const { return Iterator(size() ? n_->items.data() + n_->items.size() : nullptr); }

private:
    double Number() const {
        if (n_ == nullptr) return 0;
        if (n_->type == json_lite::Node::Type::kNumber) return n_->number;
        if (n_->type == json_lite::Node::Type::kBool) return n_->boolean ? 1 : 0;
        return 0;
    }
    const json_lite::Node* n_;
};

using JsonObjectConst = JsonVariantConst;
using JsonArrayConst = JsonVariantConst;

template <> inline double JsonVariantConst::as<double>() const { return Number(); }
template <> inline float JsonVariantConst::as<float>() const { return static_cast<float>(Number()); }
template <> inline int JsonVariantConst::as<int>() const { return static_cast<int>(Number()); }
template <> inline long JsonVariantConst::as<long>() const { return static_cast<long>(Number()); }
template <> inline uint32_t JsonVariantConst::as<uint32_t>() const {
    const double v = Number();
    return v <= 0 ? 0 : static_cast<uint32_t>(v);
}
template <> inline bool JsonVariantConst::as<bool>() const {
    return n_ && (n_->type == json_lite::Node::Type::kBool ? n_->boolean : Number() != 0);
}
template <> inline const char* JsonVariantConst::as<const char*>() const {
    return n_ && n_->type == json_lite::Node::Type::kString ? n_->text.c_str() : nullptr;
}
template <> inline JsonVariantConst JsonVariantConst::as<JsonVariantConst>() const { return *this; }

class DeserializationError {
public:
    explicit DeserializationError(bool failed) : failed_(failed) {}
    explicit operator bool() const { return failed_; }

private:
    bool failed_;
};

class JsonDocument {
public:
    JsonVariantConst operator[](const char* key) const { return JsonVariantConst(&root_)[key]; }
    JsonVariantConst operator[](int index) const { return JsonVariantConst(&root_)[index]; }
    JsonVariantConst root() const { return &root_; }

private:
    friend DeserializationError deserializeJson(JsonDocument& doc, const char* json, size_t length);
    json_lite::Node root_;
};

inline DeserializationError deserializeJson(JsonDocument& doc, const char* json, size_t length) {
    doc.root_ = {};
    return DeserializationError(!json_lite::Parse(json, length, &doc.root_));
}
