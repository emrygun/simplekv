// A short tour of the simplekv API.

#include <filesystem>
#include <iostream>
#include <string>

#include "simplekv/db.h"

int main() {
    const auto path = std::filesystem::temp_directory_path() / "simplekv-demo";
    auto db = simplekv::DB::Open({}, path.string());

    // Prints a key's value, now or as of a snapshot.
    auto show = [&](const std::string& key, simplekv::ReadOptions options = {}) {
        std::string value;
        std::cout << "  " << key << " = " << (db->Get(key, &value, options) ? value : "(not found)")
                  << "\n";
    };

    // 1. Put and get a few keys.
    std::cout << "1. put and get\n";
    db->Put("fruit:apple", "red");
    db->Put("fruit:kiwi", "green");
    db->Put("fruit:lime", "green");
    show("fruit:kiwi");

    // 2. Take a snapshot, then change things.
    std::cout << "2. take a snapshot, then change things\n";
    const auto snapshot = db->GetSnapshot();
    db->Put("fruit:kiwi", "brown");
    db->Delete("fruit:lime");
    show("fruit:kiwi");
    show("fruit:lime");

    // 3. Read as of the snapshot: the old values are still there.
    std::cout << "3. read as of the snapshot: the old values are still there\n";
    show("fruit:kiwi", {.snapshot = snapshot});
    show("fruit:lime", {.snapshot = snapshot});

    // 4. Scan every key with a prefix.
    std::cout << "4. scan every fruit\n";
    auto it = db->NewIterator({
        .lower_bound = "fruit:", 
        .upper_bound = "fruit;"
    });

    for (it->SeekToFirst(); it->Valid(); it->Next()) {
        std::cout << "  " << it->key() << " = " << it->value() << "\n";
    }
    it.reset();

    // 5. Close and reopen: the data survives.
    std::cout << "5. close and reopen: the data survives\n";
    db.reset();
    db = simplekv::DB::Open({}, path.string());
    show("fruit:apple");
    show("fruit:kiwi");
}
