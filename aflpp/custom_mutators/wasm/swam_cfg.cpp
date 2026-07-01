#include "swam_cfg.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

#include "analysis/cfg.h"
#include "ir/parents.h"

static constexpr uint32_t SWAM_CFG_SCORE_ITERS = 3U;
static constexpr double SWAM_CFG_LOOP_BOOST = 2.0;

static wasm::Expression* swam_find_enclosing_block(wasm::Parents& parents,
                                                   wasm::Expression* expr) {
    wasm::Expression* curr = expr;
    while (curr != nullptr) {
        if (curr->is<wasm::Block>()) {
            return curr;
        }
        curr = parents.getParent(curr);
    }
    return nullptr;
}

extern "C" uint32_t swam_cfg_collect_scored_blocks(BinaryenFunctionRef func_ref,
                                                   SwamScoredBlock* out_blocks,
                                                   uint32_t max_blocks) {
    if (func_ref == nullptr || out_blocks == nullptr || max_blocks == 0U) {
        return 0U;
    }

    auto* func = static_cast<wasm::Function*>(func_ref);
    if (func->body == nullptr) {
        return 0U;
    }

    wasm::Parents parents(func->body);
    wasm::analysis::CFG cfg = wasm::analysis::CFG::fromFunction(func);

    const size_t n_blocks = cfg.size();
    if (n_blocks == 0) {
        return 0U;
    }

    size_t entry_index = 0U;
    for (size_t i = 0; i < n_blocks; i++) {
        if (cfg[i].isEntry()) {
            entry_index = i;
            break;
        }
    }

    std::vector<uint32_t> depth(n_blocks, std::numeric_limits<uint32_t>::max());
    {
        std::queue<size_t> q;
        depth[entry_index] = 0U;
        q.push(entry_index);

        while (!q.empty()) {
            size_t i = q.front();
            q.pop();

            const uint32_t next_depth =
              (depth[i] == std::numeric_limits<uint32_t>::max())
                ? 0U
                : depth[i] + 1U;

            for (const auto* succ : cfg[i].succs()) {
                if (succ == nullptr) continue;
                const size_t j = (size_t)succ->getIndex();
                if (j >= n_blocks) continue;
                if (depth[j] != std::numeric_limits<uint32_t>::max()) continue;
                depth[j] = next_depth;
                q.push(j);
            }
        }
    }

    std::vector<double> curr(n_blocks, 0.0);
    std::vector<double> cum(n_blocks, 0.0);
    std::vector<double> next(n_blocks, 0.0);

    curr[entry_index] = 1.0;
    cum[entry_index] = 1.0;

    for (uint32_t iter = 0; iter < SWAM_CFG_SCORE_ITERS; iter++) {
        std::fill(next.begin(), next.end(), 0.0);

        for (size_t i = 0; i < n_blocks; i++) {
            const double mass = curr[i];
            if (!(mass > 0.0)) continue;

            const auto& succs = cfg[i].succs();
            if (succs.empty()) continue;

            const double share = mass / (double)succs.size();
            for (const auto* succ : succs) {
                if (succ == nullptr) continue;
                const size_t j = (size_t)succ->getIndex();
                if (j >= n_blocks) continue;

                double w = share;
                if (j <= i) {
                    w *= SWAM_CFG_LOOP_BOOST;
                }
                next[j] += w;
            }
        }

        for (size_t i = 0; i < n_blocks; i++) {
            cum[i] += next[i];
            curr[i] = next[i];
        }
    }

    std::unordered_map<wasm::Expression*, uint32_t> index_by_block;
    uint32_t out_count = 0U;

    for (size_t i = 0; i < n_blocks; i++) {
        const auto& bb = cfg[i];
        if (bb.size() == 0) continue;

        wasm::Expression* repr = *bb.begin();
        if (repr == nullptr) continue;

        wasm::Expression* enclosing =
          swam_find_enclosing_block(parents, repr);
        if (enclosing == nullptr) continue;

        const double score = cum[i];
        const uint32_t d = depth[i];

        auto it = index_by_block.find(enclosing);
        if (it != index_by_block.end()) {
            SwamScoredBlock* slot = &out_blocks[it->second];
            slot->score += score;
            if (d != std::numeric_limits<uint32_t>::max()) {
                slot->depth = std::max(slot->depth, d);
            }
            continue;
        }

        if (out_count >= max_blocks) {
            break;
        }

        out_blocks[out_count].block = (BinaryenExpressionRef)enclosing;
        out_blocks[out_count].score = score;
        out_blocks[out_count].depth =
          (d == std::numeric_limits<uint32_t>::max()) ? 0U : d;

        index_by_block.emplace(enclosing, out_count);
        out_count++;
    }

    return out_count;
}
