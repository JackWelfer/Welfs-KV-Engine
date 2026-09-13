#pragma once
#include <WelfKV/tables/probing/probing_table.h>
#include <cstddef>
#include <cstdint>
#include <vector>

template<std::size_t KeySize, std::size_t ValueSize, typename BucketType, typename HashFn>
class linear_probing_table : public probing_table<KeySize, ValueSize, BucketType, HashFn>
{
    public:
        using key_type = typename probing_table<KeySize, ValueSize, BucketType, HashFn>::key_type;
        using value_type = typename probing_table<KeySize, ValueSize, BucketType, HashFn>::value_type;
        using bucket_type = BucketType;
        using hash_function_type = HashFn;

        static constexpr bool uses_probing = true;
        static constexpr bool requires_addressed_bucket = false;

        explicit linear_probing_table(std::size_t num_buckets, uint64_t seed = 0)
            : probing_table<KeySize, ValueSize, BucketType, HashFn>(num_buckets, seed)
        {
        }

        bool insert(key_type key, value_type value)
        {
            const std::size_t bucket_count = this->buckets_.size();
            if (bucket_count == 0)
            {
                return false;
            }

            std::size_t index = this->start_slot(key);
            for (std::size_t probe = 0; probe < bucket_count; ++probe)
            {
                const std::size_t slot = (index + probe) % bucket_count;
                auto& bucket = this->buckets_[slot];

                if (bucket.is_empty() || bucket.contains(key))
                {
                    return bucket.insert(key, value);
                }
            }
            return false;
        }

        bool lookup(const key_type& key, value_type& value)
        {
            const std::size_t bucket_count = this->buckets_.size();
            if (bucket_count == 0)
            {
                return false;
            }

            std::size_t index = this->start_slot(key);
            for (std::size_t probe = 0; probe < bucket_count; ++probe)
            {
                const std::size_t slot = (index + probe) % bucket_count;
                auto& bucket = this->buckets_[slot];

                if (bucket.is_empty())
                {
                    return false;
                }
                if (bucket.contains(key))
                {
                    return bucket.get(key, value);
                }
            }
            return false;
        }

        bool update(key_type key, value_type value)
        {
            return insert(key, value);
        }

        bool remove(const key_type& key)
        {
            const std::size_t bucket_count = this->buckets_.size();
            if (bucket_count == 0)
            {
                return false;
            }

            std::size_t index = this->start_slot(key);
            for (std::size_t probe = 0; probe < bucket_count; ++probe)
            {
                const std::size_t slot = (index + probe) % bucket_count;
                auto& bucket = this->buckets_[slot];

                if (bucket.is_empty())
                {
                    return false;
                }
                if (bucket.contains(key))
                {
                    return bucket.remove(key);
                }
            }
            return false;
        }

        bool resize()
        {
            return false;
        }
};
