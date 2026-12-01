# simplekv

A small LSM-tree key-value engine in C++20. It's a weekend project.
The goal is a simple, non-bloated engine you can read in an afternoon.

## What's inside
- **Memtables:** a concurrent skiplist
- **SSTables:** block-based with bloom filters and block cache
- **Iterators** range scans
- **Leveled compaction** 
- **Snapshots (MVCC):** every write gets a sequence number
- **WAL** crash recovery

## Usage

```cpp
#include "simplekv/db.h"

auto db = simplekv::DB::Open({}, "/tmp/simplekv");

db->Put("hello", "world");

std::string value;
if (db->Get("hello", &value)) { /* value == "world" */ }

auto snap = db->GetSnapshot();
db->Delete("hello");
db->Get("hello", &value, {.snapshot = snap});  // still sees "world"
```

## Known limitations

- **Performance.** simplekv prioritizes code that is easy to understand over performance.
- **Unsafe behaviors:**
  - **Snapshot reads after compaction.**: Compaction can discard versions that an earlier snapshot needs.
  - **Concurrent opens.** Open each database directory only once at a time. The directory has no lock, so a second instance can remove the first writer's active WAL during recovery.
  - **Temporary files.** Use a dedicated database directory. Recovery deletes every file ending in `.tmp`, including files created by other programs.
  - **Memory growth.** Writes can exceed `max_memtables`. If writes keep outpacing flushes, frozen memtables accumulate until the process can run out of memory.
  - **SST corruption.** SST blocks lack checksums, so a damaged value can be returned undetected. A single live SST with an invalid footer can prevent the database from opening.
  - **Flush size.** Each frozen memtable is written to a single SST. A large memtable can produce a file larger than `target_file_size`, which applies only during compaction.
  - **Sequence numbers after reopen.** Recovery starts from the highest sequence number still on disk. If compaction discarded the newest deletion marker, later writes can reuse sequence numbers issued before the database closed.


## Demo

A short tour of the API (`tools/demo.cpp`, about 50 lines): put and get, a
snapshot, reads as of that snapshot, a scan, and a reopen.

```sh
./build/simplekv_demo
```

## Build & test

```sh
cmake --preset debug
cmake --build --preset debug -j
ctest --test-dir build --output-on-failure
```

Needs CMake ≥ 3.16 and a C++20 compiler. folly and GoogleTest are fetched automatically. 
