#pragma once
#include <WelfKV/common.h>
#include <cstddef>
#include <cstdint>
#include <vector>

// probing_table is the base for tables that use probing as their collision resolution mechanism.
template<std::size_t KeySize, std::size_t ValueSize, typename BucketType, typename HashFn>
class probing_table
{
    public:
        using key_type = Key<KeySize>;
        using value_type = Value<ValueSize>;
        using bucket_type = BucketType;
        using hash_function_type = HashFn;

        static constexpr std::size_t key_size = KeySize;
        static constexpr std::size_t value_size = ValueSize;

    protected:
        std::vector<BucketType> buckets_;
        uint64_t seed_;

        probing_table(std::size_t num_buckets, uint64_t seed)
            : buckets_(num_buckets)
            , seed_(seed)
        {
        }

        std::size_t start_slot(key_type key) const
        {
            return static_cast<std::size_t>(HashFn::hash(key, seed_) % buckets_.size());
        }
};
