#pragma once
#include <WelfKV/common.h>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <emmintrin.h>
#include <vector>
#include <cassert>

// reference: https://abseil.io/about/design/swisstables
template<std::size_t KeySize, std::size_t ValueSize, typename BucketType, typename HashFn>
class swiss_table
{
    public:
        using key_type = Key<KeySize>;
        using value_type = Value<ValueSize>;
        using bucket_type = BucketType;
        using hash_function_type = HashFn;

        static constexpr bool uses_probing = true;
        static constexpr bool requires_addressed_bucket = true;

        // 7-bit fingerprint stored in metadata_ (one byte per slot).
        using h2_t = uint8_t;

        // Bitmask of slots in a 16-slot group whose metadata matches h2.
        class Mask
        {
            public:
                explicit Mask(uint16_t mask = 0) : mask_(mask) {}

                bool empty() const { return mask_ == 0; }

                // Index of the lowest set bit in [0, 15], or -1 if empty.
                int lowest_set_bit() const
                {
                    if (mask_ == 0)
                    {
                        return -1;
                    }
                    return static_cast<int>(std::countr_zero(mask_));
                }

                void clear_lowest_set_bit()
                {
                    mask_ = static_cast<uint16_t>(mask_ & (mask_ - 1));
                }

                bool test(std::size_t index) const
                {
                    return (mask_ >> index) & 1;
                }

            private:
                uint16_t mask_;
        };

    protected:
        static constexpr std::size_t kGroupSize = 16;
        static constexpr uint64_t H2_BITS = 7;
        static constexpr uint64_t H2_MASK = (1ULL << H2_BITS) - 1;
        static constexpr uint64_t H1_MASK = ~H2_MASK;

        // Metadata sentinels (outside the 7-bit H2 range 0..127). DO NOT MODIFY WIHTOUT CONSIDERING CONSEQUENES (Matching functions depend on these specific values)
        static constexpr uint8_t EMPTY = 0x80;   // 128
        static constexpr uint8_t DELETED = 0xFE; // 254

        static_assert(EMPTY == 0x80);
        static_assert(DELETED == 0xFE);
        static_assert(kGroupSize == 16);

       

        std::vector<BucketType> buckets_;
        std::vector<uint8_t> metadata_;

        //SIMD Mask generators
        Mask MatchH2(__m128i group, h2_t hash) const
        {
            __m128i match = _mm_set1_epi8(static_cast<char>(hash));
            return Mask(static_cast<uint16_t>(
                _mm_movemask_epi8(_mm_cmpeq_epi8(match, group))));
        }
        
        Mask MatchEmptyOrDeleted(__m128i group) const
        {
            return Mask(static_cast<uint16_t>(
                _mm_movemask_epi8(group)));
        }

        Mask MatchEmpty(__m128i group) const
        {
            
            __m128i empty = _mm_set1_epi8(static_cast<char>(EMPTY));
            return Mask(static_cast<uint16_t>(
                _mm_movemask_epi8(
                    _mm_cmpeq_epi8(group, empty)
                )));
        }
        __m128i LoadGroup(std::size_t group_start) const 
        {
            return _mm_loadu_si128(
                reinterpret_cast<const __m128i*>(&metadata_[group_start]));
        }

        static constexpr std::size_t round_capacity(std::size_t num_buckets)
        {
            if (num_buckets <= kGroupSize)
            {
                return kGroupSize;
            }
            return ((num_buckets + kGroupSize - 1) / kGroupSize) * kGroupSize;
        }

    public:
        swiss_table(std::size_t num_buckets, uint64_t seed = 0)
            : buckets_(round_capacity(num_buckets))
            , metadata_(round_capacity(num_buckets), EMPTY)
        {
            (void)seed;
        }

    
        bool insert(key_type key, value_type value)
        {
            uint64_t hash = HashFn::hash(key);
            uint64_t h1 = (hash & H1_MASK) >> H2_BITS;
            h2_t h2 = static_cast<h2_t>(hash & H2_MASK);

            std::size_t firstDeletedSlot = buckets_.size();
            std::size_t hashed_slot = h1 % buckets_.size();
            std::size_t group_start = 
                (hashed_slot / kGroupSize) * kGroupSize;
            std::size_t starting_group = group_start;

            do
            {
                __m128i group = LoadGroup(group_start);
                Mask matches = MatchH2(group, h2);

                while (!matches.empty())
                {
                    int offset = matches.lowest_set_bit();
                    matches.clear_lowest_set_bit();

                    if (buckets_[group_start + offset].contains(key))
                    {
                        return false;
                    }
                }

                Mask empOrDel = MatchEmptyOrDeleted(group);
                Mask emp = MatchEmpty(group);

                while (!empOrDel.empty())
                {
                    int offset = empOrDel.lowest_set_bit();
                    empOrDel.clear_lowest_set_bit();

                    if (!emp.test(offset))
                    {
                        if (firstDeletedSlot == buckets_.size())
                        {
                            firstDeletedSlot = group_start + offset;
                        }
                    }
                }

                if (!emp.empty())
                {
                    int emptyOffset = emp.lowest_set_bit();

                    std::size_t insertSlot;

                    if (firstDeletedSlot != buckets_.size())
                    {
                        insertSlot = firstDeletedSlot;
                    }
                    else
                    {
                        insertSlot = group_start + emptyOffset;
                    }

                    // insert here:
                    buckets_[insertSlot].insert(key, value);
                    metadata_[insertSlot] = h2;

                    return true;
                }

                group_start += kGroupSize;
                group_start = group_start % buckets_.size();
            }
            while (group_start != starting_group);

            //Check if we have a deleted slot to try.
            if (firstDeletedSlot != buckets_.size())
            {
                // insert at firstDeletedSlot
                buckets_[firstDeletedSlot].insert(key, value);
                metadata_[firstDeletedSlot] = h2;

                return true;
            }
            return false;
        }

        bool upsert(key_type key, value_type value)
        {
            uint64_t hash = HashFn::hash(key);
            uint64_t h1 = (hash & H1_MASK) >> H2_BITS;
            h2_t h2 = static_cast<h2_t>(hash & H2_MASK);

            std::size_t firstDeletedSlot = buckets_.size();
            std::size_t hashed_slot = h1 % buckets_.size();
            std::size_t group_start = 
                (hashed_slot / kGroupSize) * kGroupSize;
            std::size_t starting_group = group_start;

            do
            {
                __m128i group = LoadGroup(group_start);
                Mask matches = MatchH2(group, h2);

                while (!matches.empty())
                {
                    int offset = matches.lowest_set_bit();
                    matches.clear_lowest_set_bit();

                    if (buckets_[group_start + offset].contains(key))
                    {
                        return buckets_[group_start + offset].insert(key, value);
                    }
                }

                Mask empOrDel = MatchEmptyOrDeleted(group);
                Mask emp = MatchEmpty(group);

                while (!empOrDel.empty())
                {
                    int offset = empOrDel.lowest_set_bit();
                    empOrDel.clear_lowest_set_bit();

                    if (!emp.test(offset))
                    {
                        if (firstDeletedSlot == buckets_.size())
                        {
                            firstDeletedSlot = group_start + offset;
                        }
                    }
                }

                if (!emp.empty())
                {
                    int emptyOffset = emp.lowest_set_bit();

                    std::size_t insertSlot;

                    if (firstDeletedSlot != buckets_.size())
                    {
                        insertSlot = firstDeletedSlot;
                    }
                    else
                    {
                        insertSlot = group_start + emptyOffset;
                    }

                    // insert here:
                    buckets_[insertSlot].insert(key, value);
                    metadata_[insertSlot] = h2;

                    return true;
                }

                group_start += kGroupSize;
                group_start = group_start % buckets_.size();
            }
            while (group_start != starting_group);

            //Check if we have a deleted slot to try.
            if (firstDeletedSlot != buckets_.size())
            {
                // insert at firstDeletedSlot
                buckets_[firstDeletedSlot].insert(key, value);
                metadata_[firstDeletedSlot] = h2;

                return true;
            }
            return false;
        }
        
        bool lookup(const key_type& key, value_type& out_value)
        {
            uint64_t hash = HashFn::hash(key);
            uint64_t h1 = (hash & H1_MASK) >> H2_BITS;
            h2_t h2 = static_cast<h2_t>(hash & H2_MASK);

            std::size_t hashed_slot = h1 % buckets_.size();
            std::size_t group_start =
                (hashed_slot / kGroupSize) * kGroupSize;
            std::size_t starting_group = group_start;

            do
            {
                __m128i group = LoadGroup(group_start);
                Mask matches = MatchH2(group, h2);

                while (!matches.empty())
                {
                    int offset = matches.lowest_set_bit();
                    matches.clear_lowest_set_bit();

                    if (buckets_[group_start + offset].contains(key))
                    {
                        return buckets_[group_start + offset].get(key, out_value);
                    }
                }

                if (!MatchEmpty(group).empty())
                {
                    return false;
                }

                group_start += kGroupSize;
                group_start = group_start % buckets_.size();
            }
            while (group_start != starting_group);

            return false;
        }

        bool update(key_type key, value_type value)
        {
            uint64_t hash = HashFn::hash(key);
            uint64_t h1 = (hash & H1_MASK) >> H2_BITS;
            h2_t h2 = static_cast<h2_t>(hash & H2_MASK);

            std::size_t hashed_slot = h1 % buckets_.size();
            std::size_t group_start =
                (hashed_slot / kGroupSize) * kGroupSize;
            std::size_t starting_group = group_start;

            do
            {
                __m128i group = LoadGroup(group_start);
                Mask matches = MatchH2(group, h2);

                while (!matches.empty())
                {
                    int offset = matches.lowest_set_bit();
                    matches.clear_lowest_set_bit();

                    if (buckets_[group_start + offset].contains(key))
                    {
                        return buckets_[group_start + offset].insert(key, value);
                    }
                }

                if (!MatchEmpty(group).empty())
                {
                    return false;
                }

                group_start += kGroupSize;
                group_start = group_start % buckets_.size();
            }
            while (group_start != starting_group);

            return false;
        }

        bool remove(const key_type& key)
        {
            uint64_t hash = HashFn::hash(key);
            uint64_t h1 = (hash & H1_MASK) >> H2_BITS;
            h2_t h2 = static_cast<h2_t>(hash & H2_MASK);

            std::size_t hashed_slot = h1 % buckets_.size();
            std::size_t group_start =
                (hashed_slot / kGroupSize) * kGroupSize;
            std::size_t starting_group = group_start;

            do
            {
                __m128i group = LoadGroup(group_start);
                Mask matches = MatchH2(group, h2);

                while (!matches.empty())
                {
                    int offset = matches.lowest_set_bit();
                    matches.clear_lowest_set_bit();

                    std::size_t slot = group_start + offset;
                    if (buckets_[slot].contains(key))
                    {
                        if (!buckets_[slot].remove(key))
                        {
                            return false;
                        }
                        metadata_[slot] = DELETED;
                        return true;
                    }
                }

                if (!MatchEmpty(group).empty())
                {
                    return false;
                }

                group_start += kGroupSize;
                group_start = group_start % buckets_.size();
            }
            while (group_start != starting_group);

            return false;
        }

};
