#ifndef SIMPLEKV_DB_DB_ITER_H
#define SIMPLEKV_DB_DB_ITER_H

#include <memory>

#include "simplekv/options.h"
#include "simplekv/iterator.h"

namespace simplekv {

std::unique_ptr<Iterator> NewDBIterator(std::unique_ptr<Iterator> internal, ReadOptions options);

}  // namespace simplekv

#endif  // SIMPLEKV_DB_DB_ITER_H
