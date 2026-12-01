#ifndef SIMPLEKV_ITERATOR_H
#define SIMPLEKV_ITERATOR_H

#include <string_view>

namespace simplekv {

// Forward iterator over sorted key/value pairs
class Iterator {
public:
    Iterator() = default;
    virtual ~Iterator() = default;

    Iterator(const Iterator&) = delete;
    Iterator& operator=(const Iterator&) = delete;

    virtual bool Valid() const = 0;
    virtual void SeekToFirst() = 0;
    
    // Positions at the first entry with key >= target.
    virtual void Seek(std::string_view target) = 0;

    // Requires Valid().
    virtual void Next() = 0;

    virtual std::string_view key() const = 0;
    virtual std::string_view value() const = 0;
};

}  // namespace simplekv

#endif  // SIMPLEKV_ITERATOR_H
