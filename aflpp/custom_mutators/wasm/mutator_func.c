#include "mutator_func.h"
#include "safe_alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static BinaryenFunctionRef wasm_pick_function_with_body(wasm_mutator_t* data,
                                                        BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return NULL;

    BinaryenIndex num_funcs = BinaryenGetNumFunctions(mod);
    if (num_funcs == 0) return NULL;

    for (int attempts = 0; attempts < 20; attempts++) {
        BinaryenIndex idx = rand_below(data->afl, num_funcs);
        BinaryenFunctionRef func = BinaryenGetFunctionByIndex(mod, idx);
        if (func != NULL && BinaryenFunctionGetBody(func) != NULL) {
            return func;
        }
    }

    for (BinaryenIndex idx = 0; idx < num_funcs; idx++) {
        BinaryenFunctionRef func = BinaryenGetFunctionByIndex(mod, idx);
        if (func != NULL && BinaryenFunctionGetBody(func) != NULL) {
            return func;
        }
    }

    return NULL;
}

static bool wasm_outlining_expr_is_safe(BinaryenExpressionRef root) {

    list_t work;
    memset(&work, 0, sizeof(list_t));

    if (root == NULL) return false;
    list_append(&work, root);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        BinaryenExpressionId id = BinaryenExpressionGetId(el);

        if (id == BinaryenBreakId() || id == BinaryenSwitchId() ||
            id == BinaryenReturnId() || id == BinaryenLocalSetId()) {
            if (work.element_prealloc_buf[0].next) {
                LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
            }
            return false;
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (child[ind]) list_append(&work, child[ind]);
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }
    return true;
}

static void wasm_outlining_collect_local_gets(wasm_mutator_t* data,
                                             BinaryenExpressionRef root,
                                             bool* used_locals,
                                             BinaryenIndex num_locals) {

    list_t work;
    memset(&work, 0, sizeof(list_t));

    if (data == NULL || data->afl == NULL || root == NULL ||
        used_locals == NULL || num_locals == 0) {
        return;
    }

    list_append(&work, root);
    LIST_FOREACH(&work, struct BinaryenExpression, {

        BinaryenExpressionId id = BinaryenExpressionGetId(el);
        if (id == BinaryenLocalGetId()) {
            BinaryenIndex idx = BinaryenLocalGetGetIndex(el);
            if (idx < num_locals) used_locals[idx] = true;
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (child[ind]) list_append(&work, child[ind]);
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }
}

static char* wasm_alloc_unique_function_name(wasm_mutator_t* data,
                                             BinaryenModuleRef mod,
                                             const char* prefix) {

    if (data == NULL || data->afl == NULL || mod == NULL || prefix == NULL) {
        return NULL;
    }

    uint32_t seed = (uint32_t)BinaryenGetNumFunctions(mod);
    for (uint32_t attempts = 0; attempts < 64; attempts++) {
        uint32_t n = seed + attempts;
        int len = snprintf(NULL, 0, "%s_%u", prefix, n);
        char* name = calloc((size_t)len + 1U, 1);
        if (name == NULL) return NULL;
        snprintf(name, (size_t)len + 1U, "%s_%u", prefix, n);

        if (BinaryenGetFunction(mod, name) == NULL) {
            return name;
        }

        free(name);
    }

    return NULL;
}

static char* wasm_alloc_unique_global_name(wasm_mutator_t* data,
                                           BinaryenModuleRef mod,
                                           const char* prefix) {

    if (data == NULL || data->afl == NULL || mod == NULL || prefix == NULL) {
        return NULL;
    }

    uint32_t seed = (uint32_t)BinaryenGetNumGlobals(mod);
    for (uint32_t attempts = 0; attempts < 64; attempts++) {
        uint32_t n = seed + attempts;
        int len = snprintf(NULL, 0, "%s_%u", prefix, n);
        char* name = calloc((size_t)len + 1U, 1);
        if (name == NULL) return NULL;
        snprintf(name, (size_t)len + 1U, "%s_%u", prefix, n);

        if (BinaryenGetGlobal(mod, name) == NULL) {
            return name;
        }

        free(name);
    }

    return NULL;

}

static bool wasm_type_is_single_value(BinaryenType ty) {

    if (ty == BinaryenTypeNone() || ty == BinaryenTypeUnreachable()) return false;
    return BinaryenTypeArity(ty) == 1;

}

static bool wasm_type_is_simple_numeric(BinaryenType ty) {

    if (!wasm_type_is_single_value(ty)) return false;
    if (ty == BinaryenTypeInt32() || ty == BinaryenTypeInt64() ||
        ty == BinaryenTypeFloat32() || ty == BinaryenTypeFloat64()) {
        return true;
    }
#ifndef DISABLE_FIXED_WIDTH_SIMD
    if (ty == BinaryenTypeVec128()) return true;
#endif
    return false;

}

static BinaryenExpressionRef wasm_make_default_value(BinaryenModuleRef mod,
                                                     BinaryenType ty) {

    if (mod == NULL) return NULL;

    if (ty == BinaryenTypeInt32()) {
        return BinaryenConst(mod, BinaryenLiteralInt32(0));
    } else if (ty == BinaryenTypeInt64()) {
        return BinaryenConst(mod, BinaryenLiteralInt64(0));
    } else if (ty == BinaryenTypeFloat32()) {
        return BinaryenConst(mod, BinaryenLiteralFloat32(0.0f));
    } else if (ty == BinaryenTypeFloat64()) {
        return BinaryenConst(mod, BinaryenLiteralFloat64(0.0));
    }
#ifndef DISABLE_FIXED_WIDTH_SIMD
    else if (ty == BinaryenTypeVec128()) {
        uint8_t zeros[16];
        memset(zeros, 0, sizeof(zeros));
        return BinaryenConst(mod, BinaryenLiteralVec128(zeros));
    }
#endif

    return NULL;

}

static BinaryenExpressionRef wasm_make_i32_condition(wasm_mutator_t* data,
                                                     BinaryenModuleRef mod,
                                                     BinaryenFunctionRef func) {

    if (data == NULL || data->afl == NULL || mod == NULL || func == NULL) return NULL;

    afl_state_t* afl = data->afl;

    /* Prefer reusing an existing i32 local to keep the condition lightweight. */
    BinaryenIndex num_locals = BinaryenFunctionGetNumLocals(func);
    BinaryenType param_type = BinaryenFunctionGetParams(func);
    BinaryenIndex num_params = BinaryenTypeArity(param_type);

    BinaryenIndex* i32_locals = NULL;
    BinaryenIndex i32_count = 0;

    BinaryenType* params = NULL;
    if (num_params > 0) {
        params = calloc(num_params, sizeof(BinaryenType));
        if (params == NULL) return NULL;
        BinaryenTypeExpand(param_type, params);
    }

    for (BinaryenIndex i = 0; i < num_locals; i++) {
        BinaryenType lty;
        if (i < num_params) {
            lty = params[i];
        } else {
            lty = BinaryenFunctionGetVar(func, i - num_params);
        }
        if (lty == BinaryenTypeInt32()) {
            if (!SAFE_REALLOC_ARRAY(i32_locals, i32_count, BinaryenIndex)) {
                free(i32_locals);
                i32_locals = NULL;
                i32_count = 0;
                break;
            }
            i32_locals[i32_count++] = i;
        }
    }

    BinaryenExpressionRef cond = NULL;
    if (i32_count > 0 && rand_below(afl, 2) == 0) {
        BinaryenIndex chosen = i32_locals[rand_below(afl, i32_count)];
        cond = BinaryenLocalGet(mod, chosen, BinaryenTypeInt32());
    } else {
        /* Random constant 0 or 1 */
        cond = BinaryenConst(mod, BinaryenLiteralInt32((int32_t)rand_below(afl, 2)));
    }

    free(params);
    free(i32_locals);
    return cond;

}

static bool wasm_fragment_safe_for_insertion(BinaryenExpressionRef root) {

    if (root == NULL) return false;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, root);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        BinaryenExpressionId id = BinaryenExpressionGetId(el);
        if (id == BinaryenBreakId() || id == BinaryenSwitchId() ||
            id == BinaryenReturnId()) {
            if (work.element_prealloc_buf[0].next) {
                LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
            }
            return false;
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (child[ind]) list_append(&work, child[ind]);
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }
    return true;

}

u32 wasm_outline_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    /* Collect outline candidates: expressions with a non-unreachable type and
       without disallowed control/locals that would require complex capture. */
    BinaryenExpressionRef* candidates = NULL;
    BinaryenExpressionRef* parents = NULL;
    BinaryenIndex* parent_indices = NULL;
    BinaryenIndex num_candidates = 0;

    list_t work;
    memset(&work, 0, sizeof(list_t));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        if (el == body) {
            BinaryenType ty = BinaryenExpressionGetType(el);
            if (ty != BinaryenTypeUnreachable() && wasm_outlining_expr_is_safe(el)) {
                if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                    free(candidates);
                    free(parents);
                    free(parent_indices);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num_candidates] = el;
                parents[num_candidates] = NULL;
                parent_indices[num_candidates] = (BinaryenIndex)-1;
                num_candidates++;
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;

            list_append(&work, child[ind]);

            BinaryenType cty = BinaryenExpressionGetType(child[ind]);
            if (cty != BinaryenTypeUnreachable() && wasm_outlining_expr_is_safe(child[ind])) {
                if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                    free(child);
                    free(candidates);
                    free(parents);
                    free(parent_indices);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num_candidates] = child[ind];
                parents[num_candidates] = el;
                parent_indices[num_candidates] = ind;
                num_candidates++;
            }
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    if (num_candidates == 0) {
        free(candidates);
        free(parents);
        free(parent_indices);
        return 0;
    }

    BinaryenIndex selected = rand_below(afl, num_candidates);
    BinaryenExpressionRef target_expr = candidates[selected];
    BinaryenExpressionRef parent_expr = parents[selected];
    BinaryenIndex child_index = parent_indices[selected];
    BinaryenType result_type = BinaryenExpressionGetType(target_expr);

    free(candidates);
    free(parents);
    free(parent_indices);

    if (result_type == BinaryenTypeUnreachable()) return 0;

    BinaryenIndex num_locals = BinaryenFunctionGetNumLocals(func);
    bool* used_locals = NULL;
    if (num_locals > 0) {
        used_locals = calloc(num_locals, sizeof(bool));
        if (used_locals == NULL) return 0;
        wasm_outlining_collect_local_gets(data, target_expr, used_locals, num_locals);
    }

    BinaryenIndex num_params = BinaryenTypeArity(BinaryenFunctionGetParams(func));
    BinaryenType* params = NULL;
    if (num_params > 0) {
        params = calloc(num_params, sizeof(BinaryenType));
        if (params == NULL) {
            free(used_locals);
            return 0;
        }
        BinaryenTypeExpand(BinaryenFunctionGetParams(func), params);
    }

    BinaryenIndex captured = 0;
    BinaryenIndex* captured_indices = NULL;
    if (used_locals != NULL) {
        for (BinaryenIndex i = 0; i < num_locals; i++) {
            if (used_locals[i]) captured++;
        }
    }

    BinaryenType param_type = BinaryenTypeNone();
    BinaryenType* captured_types = NULL;
    int32_t* local_remap = NULL;

    if (captured > 0) {
        captured_indices = calloc(captured, sizeof(BinaryenIndex));
        captured_types = calloc(captured, sizeof(BinaryenType));
        local_remap = calloc(num_locals, sizeof(int32_t));
        if (captured_indices == NULL || captured_types == NULL || local_remap == NULL) {
            free(local_remap);
            free(captured_indices);
            free(captured_types);
            free(params);
            free(used_locals);
            return 0;
        }

        for (BinaryenIndex i = 0; i < num_locals; i++) local_remap[i] = -1;

        BinaryenIndex out_i = 0;
        for (BinaryenIndex i = 0; i < num_locals; i++) {
            if (!used_locals[i]) continue;
            captured_indices[out_i] = i;
            local_remap[i] = (int32_t)out_i;

            BinaryenType ty;
            if (i < num_params) {
                ty = params[i];
            } else {
                ty = BinaryenFunctionGetVar(func, i - num_params);
            }
            captured_types[out_i] = ty;
            out_i++;
        }

        param_type = BinaryenTypeCreate(captured_types, captured);
    }

    BinaryenExpressionRef outlined_body = BinaryenExpressionCopy(target_expr, mod);
    if (outlined_body == NULL) {
        free(local_remap);
        free(captured_indices);
        free(captured_types);
        free(params);
        free(used_locals);
        return 0;
    }

    /* Remap local.get indices inside the outlined copy so it refers to the
       new function's parameters. */
    if (captured > 0 && local_remap != NULL) {
        list_t remap_work;
        memset(&remap_work, 0, sizeof(list_t));
        list_append(&remap_work, outlined_body);
        LIST_FOREACH(&remap_work, struct BinaryenExpression, {
            if (BinaryenExpressionGetId(el) == BinaryenLocalGetId()) {
                BinaryenIndex old = BinaryenLocalGetGetIndex(el);
                if (old < num_locals && local_remap[old] >= 0) {
                    BinaryenLocalGetSetIndex(el, (BinaryenIndex)local_remap[old]);
                }
            }

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);
            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) list_append(&remap_work, child[ind]);
            }
            free(child);

            if (el_box->next != next) next = el_box->next;
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
        });
        if (remap_work.element_prealloc_buf[0].next) {
            LIST_FOREACH_CLEAR(&remap_work, struct BinaryenExpression, {});
        }
    }

    char* new_name = wasm_alloc_unique_function_name(data, mod, "swam_out");
    if (new_name == NULL) {
        free(local_remap);
        free(captured_indices);
        free(captured_types);
        free(params);
        free(used_locals);
        return 0;
    }

    BinaryenFunctionRef new_func =
        BinaryenAddFunction(mod, new_name, param_type, result_type, NULL, 0, outlined_body);
    free(new_name);

    if (new_func == NULL) {
        free(local_remap);
        free(captured_indices);
        free(captured_types);
        free(params);
        free(used_locals);
        return 0;
    }

    BinaryenExpressionRef* args = NULL;
    if (captured > 0) {
        args = calloc(captured, sizeof(BinaryenExpressionRef));
        if (args == NULL) {
            free(local_remap);
            free(captured_indices);
            free(captured_types);
            free(params);
            free(used_locals);
            return 0;
        }
        for (BinaryenIndex i = 0; i < captured; i++) {
            BinaryenIndex local_idx = captured_indices[i];
            BinaryenType ty = captured_types[i];
            args[i] = BinaryenLocalGet(mod, local_idx, ty);
        }
    }

    BinaryenExpressionRef call =
        BinaryenCall(mod, BinaryenFunctionGetName(new_func), args, captured, result_type);
    free(args);

    free(local_remap);
    free(captured_indices);
    free(captured_types);
    free(params);
    free(used_locals);

    if (call == NULL) return 0;

    if (parent_expr == NULL) {
        BinaryenFunctionSetBody(func, call);
    } else {
        wasm_set_children_expr(parent_expr, call, child_index);
    }

    return 1;
}

u32 wasm_clone_function_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    const char* orig_name = BinaryenFunctionGetName(func);
    if (orig_name == NULL) return 0;

    BinaryenType param_type = BinaryenFunctionGetParams(func);
    BinaryenType result_type = BinaryenFunctionGetResults(func);

    BinaryenIndex num_vars = BinaryenFunctionGetNumVars(func);
    BinaryenType* vars = NULL;
    if (num_vars > 0) {
        vars = calloc(num_vars, sizeof(BinaryenType));
        if (vars == NULL) return 0;
        for (BinaryenIndex i = 0; i < num_vars; i++) {
            vars[i] = BinaryenFunctionGetVar(func, i);
        }
    }

    BinaryenExpressionRef cloned_body = BinaryenExpressionCopy(body, mod);
    if (cloned_body == NULL) {
        free(vars);
        return 0;
    }

    char* new_name = wasm_alloc_unique_function_name(data, mod, "swam_clone");
    if (new_name == NULL) {
        free(vars);
        return 0;
    }

    BinaryenFunctionRef new_func =
        BinaryenAddFunction(mod, new_name, param_type, result_type, vars, num_vars, cloned_body);
    free(vars);

    if (new_func == NULL) {
        free(new_name);
        return 0;
    }

    const char* clone_name = BinaryenFunctionGetName(new_func);
    if (clone_name == NULL) {
        free(new_name);
        return 0;
    }

    /* Rewire some direct calls from orig_name to new_name. */
    u32 rewired = 0;
    BinaryenIndex num_funcs = BinaryenGetNumFunctions(mod);
    for (BinaryenIndex fidx = 0; fidx < num_funcs; fidx++) {
        BinaryenFunctionRef f = BinaryenGetFunctionByIndex(mod, fidx);
        if (f == NULL) continue;
        BinaryenExpressionRef fbody = BinaryenFunctionGetBody(f);
        if (fbody == NULL) continue;

        list_t work;
        memset(&work, 0, sizeof(list_t));
        list_append(&work, fbody);

        LIST_FOREACH(&work, struct BinaryenExpression, {

            if (BinaryenExpressionGetId(el) == BinaryenCallId()) {
                const char* target = BinaryenCallGetTarget(el);
                if (target && strcmp(target, orig_name) == 0 && rand_below(afl, 4) == 0) {
                    BinaryenCallSetTarget(el, clone_name);
                    rewired++;
                }
            }

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);
            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) list_append(&work, child[ind]);
            }
            free(child);

            if (el_box->next != next) next = el_box->next;
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();

        });

        if (work.element_prealloc_buf[0].next) {
            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
        }
    }

    free(new_name);
    return (rewired > 0) ? rewired : 1;
}

u32 wasm_local_intro_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* candidates = NULL;
    BinaryenExpressionRef* parents = NULL;
    BinaryenIndex* parent_indices = NULL;
    BinaryenIndex num_candidates = 0;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        if (el == body) {
            BinaryenType ty = BinaryenExpressionGetType(el);
            if (wasm_type_is_single_value(ty)) {
                if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                    free(candidates);
                    free(parents);
                    free(parent_indices);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num_candidates] = el;
                parents[num_candidates] = NULL;
                parent_indices[num_candidates] = (BinaryenIndex)-1;
                num_candidates++;
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;
            list_append(&work, child[ind]);

            BinaryenType ty = BinaryenExpressionGetType(child[ind]);
            if (wasm_type_is_single_value(ty)) {
                if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                    free(child);
                    free(candidates);
                    free(parents);
                    free(parent_indices);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num_candidates] = child[ind];
                parents[num_candidates] = el;
                parent_indices[num_candidates] = ind;
                num_candidates++;
            }
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    if (num_candidates == 0) {
        free(candidates);
        free(parents);
        free(parent_indices);
        return 0;
    }

    BinaryenIndex selected = rand_below(afl, num_candidates);
    BinaryenExpressionRef target = candidates[selected];
    BinaryenExpressionRef parent = parents[selected];
    BinaryenIndex parent_index = parent_indices[selected];

    free(candidates);
    free(parents);
    free(parent_indices);

    BinaryenType ty = BinaryenExpressionGetType(target);
    if (!wasm_type_is_single_value(ty)) return 0;

    BinaryenIndex local_idx = BinaryenFunctionAddVar(func, ty);

    BinaryenExpressionRef set = BinaryenLocalSet(mod, local_idx, target);
    BinaryenExpressionRef get = BinaryenLocalGet(mod, local_idx, ty);
    if (set == NULL || get == NULL) return 0;

    BinaryenExpressionRef* children = calloc(2, sizeof(BinaryenExpressionRef));
    if (children == NULL) return 0;
    children[0] = set;
    children[1] = get;

    BinaryenExpressionRef block = BinaryenBlock(mod, NULL, children, 2, ty);
    free(children);
    if (block == NULL) return 0;

    if (parent == NULL) {
        BinaryenFunctionSetBody(func, block);
    } else {
        wasm_set_children_expr(parent, block, parent_index);
    }

    return 1;

}

u32 wasm_control_wrap_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* candidates = NULL;
    BinaryenExpressionRef* parents = NULL;
    BinaryenIndex* parent_indices = NULL;
    BinaryenIndex num_candidates = 0;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        if (el == body) {
            BinaryenType ty = BinaryenExpressionGetType(el);
            if (wasm_type_is_simple_numeric(ty)) {
                if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                    free(candidates);
                    free(parents);
                    free(parent_indices);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num_candidates] = el;
                parents[num_candidates] = NULL;
                parent_indices[num_candidates] = (BinaryenIndex)-1;
                num_candidates++;
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;
            list_append(&work, child[ind]);

            BinaryenType ty = BinaryenExpressionGetType(child[ind]);
            if (wasm_type_is_simple_numeric(ty)) {
                if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                    free(child);
                    free(candidates);
                    free(parents);
                    free(parent_indices);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num_candidates] = child[ind];
                parents[num_candidates] = el;
                parent_indices[num_candidates] = ind;
                num_candidates++;
            }
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    if (num_candidates == 0) {
        free(candidates);
        free(parents);
        free(parent_indices);
        return 0;
    }

    BinaryenIndex selected = rand_below(afl, num_candidates);
    BinaryenExpressionRef target = candidates[selected];
    BinaryenExpressionRef parent = parents[selected];
    BinaryenIndex parent_index = parent_indices[selected];
    free(candidates);
    free(parents);
    free(parent_indices);

    BinaryenType ty = BinaryenExpressionGetType(target);
    if (!wasm_type_is_simple_numeric(ty)) return 0;

    BinaryenExpressionRef cond = wasm_make_i32_condition(data, mod, func);
    if (cond == NULL) return 0;

    BinaryenExpressionRef else_expr = NULL;
    if (rand_below(afl, 2) == 0) {
        else_expr = wasm_make_default_value(mod, ty);
    } else {
        else_expr = BinaryenExpressionCopy(target, mod);
    }
    if (else_expr == NULL) return 0;

    BinaryenExpressionRef if_expr = BinaryenIf(mod, cond, target, else_expr);
    if (if_expr == NULL) return 0;

    if (parent == NULL) {
        BinaryenFunctionSetBody(func, if_expr);
    } else {
        wasm_set_children_expr(parent, if_expr, parent_index);
    }

    return 1;

}

u32 wasm_fragment_insert_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* frags = NULL;
    BinaryenIndex num_frags = 0;

    list_t frag_work;
    memset(&frag_work, 0, sizeof(frag_work));
    list_append(&frag_work, body);

    LIST_FOREACH(&frag_work, struct BinaryenExpression, {

        BinaryenType ty = BinaryenExpressionGetType(el);
        if (ty != BinaryenTypeUnreachable() && wasm_fragment_safe_for_insertion(el)) {
            if (!SAFE_REALLOC_ARRAY(frags, num_frags, BinaryenExpressionRef)) {
                free(frags);
                if (frag_work.element_prealloc_buf[0].next) {
                    LIST_FOREACH_CLEAR(&frag_work, struct BinaryenExpression, {});
                }
                return 0;
            }
            frags[num_frags++] = el;
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (child[ind]) list_append(&frag_work, child[ind]);
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (frag_work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&frag_work, struct BinaryenExpression, {});
    }

    if (num_frags == 0) {
        free(frags);
        return 0;
    }

    /* Collect insertion sites (parent pointer + child index) */
    BinaryenExpressionRef* sites = NULL;
    BinaryenExpressionRef* site_parents = NULL;
    BinaryenIndex* site_indices = NULL;
    BinaryenIndex num_sites = 0;

    list_t site_work;
    memset(&site_work, 0, sizeof(site_work));
    list_append(&site_work, body);

    LIST_FOREACH(&site_work, struct BinaryenExpression, {

        if (el == body) {
            BinaryenType ty = BinaryenExpressionGetType(el);
            if (ty != BinaryenTypeUnreachable()) {
                if (!SAFE_REALLOC_ARRAY(sites, num_sites, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(site_parents, num_sites, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(site_indices, num_sites, BinaryenIndex)) {
                    free(frags);
                    free(sites);
                    free(site_parents);
                    free(site_indices);
                    if (site_work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&site_work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                sites[num_sites] = el;
                site_parents[num_sites] = NULL;
                site_indices[num_sites] = (BinaryenIndex)-1;
                num_sites++;
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;
            list_append(&site_work, child[ind]);

            BinaryenType ty = BinaryenExpressionGetType(child[ind]);
            if (ty != BinaryenTypeUnreachable()) {
                if (!SAFE_REALLOC_ARRAY(sites, num_sites, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(site_parents, num_sites, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(site_indices, num_sites, BinaryenIndex)) {
                    free(child);
                    free(frags);
                    free(sites);
                    free(site_parents);
                    free(site_indices);
                    if (site_work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&site_work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                sites[num_sites] = child[ind];
                site_parents[num_sites] = el;
                site_indices[num_sites] = ind;
                num_sites++;
            }
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (site_work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&site_work, struct BinaryenExpression, {});
    }

    if (num_sites == 0) {
        free(frags);
        free(sites);
        free(site_parents);
        free(site_indices);
        return 0;
    }

    BinaryenExpressionRef frag_src = frags[rand_below(afl, num_frags)];
    BinaryenIndex site_sel = rand_below(afl, num_sites);
    BinaryenExpressionRef target = sites[site_sel];
    BinaryenExpressionRef parent = site_parents[site_sel];
    BinaryenIndex parent_index = site_indices[site_sel];

    free(frags);
    free(sites);
    free(site_parents);
    free(site_indices);

    if (frag_src == NULL || target == NULL) return 0;

    BinaryenExpressionRef frag_copy = BinaryenExpressionCopy(frag_src, mod);
    if (frag_copy == NULL) return 0;

    BinaryenType frag_ty = BinaryenExpressionGetType(frag_copy);
    if (frag_ty == BinaryenTypeUnreachable()) return 0;

    BinaryenExpressionRef stmt = NULL;
    if (frag_ty == BinaryenTypeNone()) {
        stmt = frag_copy;
    } else {
        stmt = BinaryenDrop(mod, frag_copy);
    }
    if (stmt == NULL) return 0;

    BinaryenType target_ty = BinaryenExpressionGetType(target);
    if (target_ty == BinaryenTypeUnreachable()) return 0;

    BinaryenExpressionRef* children = calloc(2, sizeof(BinaryenExpressionRef));
    if (children == NULL) return 0;
    children[0] = stmt;
    children[1] = target;

    BinaryenExpressionRef block = BinaryenBlock(mod, NULL, children, 2, target_ty);
    free(children);
    if (block == NULL) return 0;

    if (parent == NULL) {
        BinaryenFunctionSetBody(func, block);
    } else {
        wasm_set_children_expr(parent, block, parent_index);
    }

    return 1;

}

u32 wasm_call_wrap_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = NULL;

    for (int attempts = 0; attempts < 20; attempts++) {
        BinaryenFunctionRef candidate = wasm_pick_function_with_body(data, mod);
        if (candidate == NULL) break;
        const char* name = BinaryenFunctionGetName(candidate);
        if (name == NULL) continue;
        if (strncmp(name, "swam_wrap_", 10) == 0) continue;
        func = candidate;
        break;
    }
    if (func == NULL) {
        func = wasm_pick_function_with_body(data, mod);
        if (func == NULL) return 0;
    }

    const char* orig_name = BinaryenFunctionGetName(func);
    if (orig_name == NULL) return 0;
    if (strncmp(orig_name, "swam_wrap_", 10) == 0) return 0;

    BinaryenType param_type = BinaryenFunctionGetParams(func);
    BinaryenType result_type = BinaryenFunctionGetResults(func);

    BinaryenIndex num_params = BinaryenTypeArity(param_type);
    BinaryenType* params = NULL;
    if (num_params > 0) {
        params = calloc(num_params, sizeof(BinaryenType));
        if (params == NULL) return 0;
        BinaryenTypeExpand(param_type, params);
    }

    BinaryenExpressionRef* args = NULL;
    if (num_params > 0) {
        args = calloc(num_params, sizeof(BinaryenExpressionRef));
        if (args == NULL) {
            free(params);
            return 0;
        }
        for (BinaryenIndex i = 0; i < num_params; i++) {
            args[i] = BinaryenLocalGet(mod, i, params[i]);
        }
    }

    BinaryenExpressionRef call = BinaryenCall(mod, orig_name, args, num_params, result_type);
    free(args);
    free(params);
    if (call == NULL) return 0;

    char* wrap_name = wasm_alloc_unique_function_name(data, mod, "swam_wrap");
    if (wrap_name == NULL) return 0;

    BinaryenFunctionRef wrap_func =
        BinaryenAddFunction(mod, wrap_name, param_type, result_type, NULL, 0, call);
    if (wrap_func == NULL) {
        free(wrap_name);
        return 0;
    }

    const char* wrap_interned = BinaryenFunctionGetName(wrap_func);
    free(wrap_name);
    if (wrap_interned == NULL) return 0;

    u32 rewired = 0;
    BinaryenIndex num_funcs = BinaryenGetNumFunctions(mod);
    for (BinaryenIndex fidx = 0; fidx < num_funcs; fidx++) {
        BinaryenFunctionRef f = BinaryenGetFunctionByIndex(mod, fidx);
        if (f == NULL) continue;
        BinaryenExpressionRef fbody = BinaryenFunctionGetBody(f);
        if (fbody == NULL) continue;

        list_t work;
        memset(&work, 0, sizeof(work));
        list_append(&work, fbody);

        LIST_FOREACH(&work, struct BinaryenExpression, {

            if (BinaryenExpressionGetId(el) == BinaryenCallId()) {
                const char* target = BinaryenCallGetTarget(el);
                if (target && strcmp(target, orig_name) == 0 && rand_below(afl, 4) == 0) {
                    BinaryenCallSetTarget(el, wrap_interned);
                    rewired++;
                }
            }

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);
            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) list_append(&work, child[ind]);
            }
            free(child);

            if (el_box->next != next) next = el_box->next;
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();

        });

        if (work.element_prealloc_buf[0].next) {
            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
        }
    }

    return (rewired > 0) ? rewired : 1;

}

u32 wasm_const_to_global_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* candidates = NULL;
    BinaryenExpressionRef* parents = NULL;
    BinaryenIndex* parent_indices = NULL;
    BinaryenIndex num_candidates = 0;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        if (el == body) {
            if (BinaryenExpressionGetId(el) == BinaryenConstId()) {
                BinaryenType ty = BinaryenExpressionGetType(el);
                if (wasm_type_is_simple_numeric(ty)) {
                    if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                        free(candidates);
                        free(parents);
                        free(parent_indices);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    candidates[num_candidates] = el;
                    parents[num_candidates] = NULL;
                    parent_indices[num_candidates] = (BinaryenIndex)-1;
                    num_candidates++;
                }
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;
            list_append(&work, child[ind]);

            if (BinaryenExpressionGetId(child[ind]) == BinaryenConstId()) {
                BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                if (wasm_type_is_simple_numeric(ty)) {
                    if (!SAFE_REALLOC_ARRAY(candidates, num_candidates, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(parents, num_candidates, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(parent_indices, num_candidates, BinaryenIndex)) {
                        free(child);
                        free(candidates);
                        free(parents);
                        free(parent_indices);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    candidates[num_candidates] = child[ind];
                    parents[num_candidates] = el;
                    parent_indices[num_candidates] = ind;
                    num_candidates++;
                }
            }
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    if (num_candidates == 0) {
        free(candidates);
        free(parents);
        free(parent_indices);
        return 0;
    }

    BinaryenIndex selected = rand_below(afl, num_candidates);
    BinaryenExpressionRef target = candidates[selected];
    BinaryenExpressionRef parent = parents[selected];
    BinaryenIndex parent_index = parent_indices[selected];

    free(candidates);
    free(parents);
    free(parent_indices);

    BinaryenType ty = BinaryenExpressionGetType(target);
    if (!wasm_type_is_simple_numeric(ty)) return 0;

    struct BinaryenLiteral lit;
    memset(&lit, 0, sizeof(lit));
    if (ty == BinaryenTypeInt32()) {
        lit = BinaryenLiteralInt32(BinaryenConstGetValueI32(target));
    } else if (ty == BinaryenTypeInt64()) {
        lit = BinaryenLiteralInt64(BinaryenConstGetValueI64(target));
    } else if (ty == BinaryenTypeFloat32()) {
        lit = BinaryenLiteralFloat32(BinaryenConstGetValueF32(target));
    } else if (ty == BinaryenTypeFloat64()) {
        lit = BinaryenLiteralFloat64(BinaryenConstGetValueF64(target));
#ifndef DISABLE_FIXED_WIDTH_SIMD
    } else if (ty == BinaryenTypeVec128()) {
        uint8_t bytes[16];
        BinaryenConstGetValueV128(target, bytes);
        lit = BinaryenLiteralVec128(bytes);
#endif
    } else {
        return 0;
    }

    BinaryenExpressionRef init = BinaryenConst(mod, lit);
    if (init == NULL) return 0;

    char* gname = wasm_alloc_unique_global_name(data, mod, "swam_gconst");
    if (gname == NULL) return 0;

    BinaryenGlobalRef g = BinaryenAddGlobal(mod, gname, ty, false, init);
    if (g == NULL) {
        free(gname);
        return 0;
    }

    BinaryenExpressionRef get = BinaryenGlobalGet(mod, gname, ty);
    if (get == NULL) {
        free(gname);
        return 0;
    }

    if (parent == NULL) {
        BinaryenFunctionSetBody(func, get);
    } else {
        wasm_set_children_expr(parent, get, parent_index);
    }

    free(gname);
    return 1;

}

u32 wasm_block_split_merge_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* split_blocks = NULL;
    BinaryenIndex split_cnt = 0;

    BinaryenExpressionRef* merge_outer = NULL;
    BinaryenIndex* merge_child_index = NULL;
    BinaryenIndex merge_cnt = 0;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        if (BinaryenExpressionGetId(el) == BinaryenBlockId()) {

            const char* name = BinaryenBlockGetName(el);
            bool unnamed = (name == NULL || name[0] == '\0');

            if (unnamed) {

                BinaryenIndex n = BinaryenBlockGetNumChildren(el);
                BinaryenType outer_ty = BinaryenExpressionGetType(el);

                if (outer_ty != BinaryenTypeUnreachable() && n >= 2) {
                    if (!SAFE_REALLOC_ARRAY(split_blocks, split_cnt, BinaryenExpressionRef)) {
                        free(split_blocks);
                        free(merge_outer);
                        free(merge_child_index);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    split_blocks[split_cnt++] = el;
                }

                /* Check for merge opportunities: an unnamed block child. */
                for (BinaryenIndex i = 0; i < n; i++) {
                    BinaryenExpressionRef child = BinaryenBlockGetChildAt(el, i);
                    if (child == NULL) continue;
                    if (BinaryenExpressionGetId(child) != BinaryenBlockId()) continue;

                    const char* cname = BinaryenBlockGetName(child);
                    bool child_unnamed = (cname == NULL || cname[0] == '\0');
                    if (!child_unnamed) continue;

                    BinaryenType child_ty = BinaryenExpressionGetType(child);
                    if (child_ty == BinaryenTypeUnreachable()) continue;

                    bool ok = false;
                    if (i < n - 1) {
                        ok = (child_ty == BinaryenTypeNone());
                    } else {
                        ok = (child_ty == outer_ty);
                    }
                    if (!ok) continue;

                    if (!SAFE_REALLOC_ARRAY(merge_outer, merge_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(merge_child_index, merge_cnt, BinaryenIndex)) {
                        free(split_blocks);
                        free(merge_outer);
                        free(merge_child_index);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    merge_outer[merge_cnt] = el;
                    merge_child_index[merge_cnt] = i;
                    merge_cnt++;
                }
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (child[ind]) list_append(&work, child[ind]);
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    bool can_split = (split_cnt > 0);
    bool can_merge = (merge_cnt > 0);
    if (!can_split && !can_merge) {
        free(split_blocks);
        free(merge_outer);
        free(merge_child_index);
        return 0;
    }

    bool do_merge = false;
    if (can_split && can_merge) {
        do_merge = (rand_below(afl, 2) == 0);
    } else {
        do_merge = can_merge;
    }

    if (do_merge) {

        BinaryenIndex pick = rand_below(afl, merge_cnt);
        BinaryenExpressionRef outer = merge_outer[pick];
        BinaryenIndex idx = merge_child_index[pick];

        free(split_blocks);
        free(merge_outer);
        free(merge_child_index);

        if (outer == NULL) return 0;
        if (BinaryenExpressionGetId(outer) != BinaryenBlockId()) return 0;

        BinaryenIndex outer_n = BinaryenBlockGetNumChildren(outer);
        if (idx >= outer_n) return 0;

        BinaryenExpressionRef inner = BinaryenBlockRemoveChildAt(outer, idx);
        if (inner == NULL) return 0;
        if (BinaryenExpressionGetId(inner) != BinaryenBlockId()) return 0;

        BinaryenIndex inner_n = BinaryenBlockGetNumChildren(inner);

        /* Move children from inner into outer at the removed position. */
        for (BinaryenIndex j = inner_n; j > 0; j--) {
            BinaryenExpressionRef moved = BinaryenBlockRemoveChildAt(inner, j - 1);
            if (moved) {
                BinaryenBlockInsertChildAt(outer, idx, moved);
            }
        }

        BinaryenExpressionFinalize(outer);
        return 1;

    } else {

        BinaryenIndex pick = rand_below(afl, split_cnt);
        BinaryenExpressionRef outer = split_blocks[pick];

        free(split_blocks);
        free(merge_outer);
        free(merge_child_index);

        if (outer == NULL) return 0;
        if (BinaryenExpressionGetId(outer) != BinaryenBlockId()) return 0;

        BinaryenIndex n = BinaryenBlockGetNumChildren(outer);
        if (n < 2) return 0;

        BinaryenIndex split_at = 1 + rand_below(afl, n - 1);
        BinaryenIndex tail_len = n - split_at;
        if (tail_len == 0) return 0;

        BinaryenExpressionRef* tail = calloc(tail_len, sizeof(BinaryenExpressionRef));
        if (tail == NULL) return 0;

        for (BinaryenIndex j = 0; j < tail_len; j++) {
            BinaryenIndex remove_idx = n - 1 - j;
            BinaryenExpressionRef moved = BinaryenBlockRemoveChildAt(outer, remove_idx);
            tail[tail_len - 1 - j] = moved;
        }

        BinaryenType ty = BinaryenExpressionGetType(outer);
        BinaryenExpressionRef inner = BinaryenBlock(mod, NULL, tail, tail_len, ty);
        free(tail);
        if (inner == NULL) return 0;

        BinaryenBlockAppendChild(outer, inner);
        BinaryenExpressionFinalize(inner);
        BinaryenExpressionFinalize(outer);
        return 1;

    }

}

u32 wasm_if_select_rewrite_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* if_nodes = NULL;
    BinaryenExpressionRef* if_parents = NULL;
    BinaryenIndex* if_parent_idx = NULL;
    BinaryenIndex if_cnt = 0;

    BinaryenExpressionRef* sel_nodes = NULL;
    BinaryenExpressionRef* sel_parents = NULL;
    BinaryenIndex* sel_parent_idx = NULL;
    BinaryenIndex sel_cnt = 0;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);

        if (el == body) {
            if (BinaryenExpressionGetId(el) == BinaryenIfId()) {
                BinaryenExpressionRef cond = BinaryenIfGetCondition(el);
                BinaryenExpressionRef t = BinaryenIfGetIfTrue(el);
                BinaryenExpressionRef f = BinaryenIfGetIfFalse(el);
                BinaryenType ty = BinaryenExpressionGetType(el);
                if (cond && t && f &&
                    BinaryenExpressionGetType(cond) == BinaryenTypeInt32() &&
                    wasm_type_is_simple_numeric(ty) &&
                    BinaryenExpressionGetType(t) == ty &&
                    BinaryenExpressionGetType(f) == ty) {
                    if (!SAFE_REALLOC_ARRAY(if_nodes, if_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(if_parents, if_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(if_parent_idx, if_cnt, BinaryenIndex)) {
                        free(child);
                        free(if_nodes); free(if_parents); free(if_parent_idx);
                        free(sel_nodes); free(sel_parents); free(sel_parent_idx);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    if_nodes[if_cnt] = el;
                    if_parents[if_cnt] = NULL;
                    if_parent_idx[if_cnt] = (BinaryenIndex)-1;
                    if_cnt++;
                }
            } else if (BinaryenExpressionGetId(el) == BinaryenSelectId()) {
                BinaryenExpressionRef cond = BinaryenSelectGetCondition(el);
                BinaryenExpressionRef t = BinaryenSelectGetIfTrue(el);
                BinaryenExpressionRef f = BinaryenSelectGetIfFalse(el);
                BinaryenType ty = BinaryenExpressionGetType(el);
                if (cond && t && f &&
                    BinaryenExpressionGetType(cond) == BinaryenTypeInt32() &&
                    wasm_type_is_simple_numeric(ty) &&
                    BinaryenExpressionGetType(t) == ty &&
                    BinaryenExpressionGetType(f) == ty) {
                    if (!SAFE_REALLOC_ARRAY(sel_nodes, sel_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(sel_parents, sel_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(sel_parent_idx, sel_cnt, BinaryenIndex)) {
                        free(child);
                        free(if_nodes); free(if_parents); free(if_parent_idx);
                        free(sel_nodes); free(sel_parents); free(sel_parent_idx);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    sel_nodes[sel_cnt] = el;
                    sel_parents[sel_cnt] = NULL;
                    sel_parent_idx[sel_cnt] = (BinaryenIndex)-1;
                    sel_cnt++;
                }
            }
        }

        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;
            list_append(&work, child[ind]);

            BinaryenExpressionId cid = BinaryenExpressionGetId(child[ind]);
            if (cid == BinaryenIfId()) {
                BinaryenExpressionRef cond = BinaryenIfGetCondition(child[ind]);
                BinaryenExpressionRef t = BinaryenIfGetIfTrue(child[ind]);
                BinaryenExpressionRef f = BinaryenIfGetIfFalse(child[ind]);
                BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                if (cond && t && f &&
                    BinaryenExpressionGetType(cond) == BinaryenTypeInt32() &&
                    wasm_type_is_simple_numeric(ty) &&
                    BinaryenExpressionGetType(t) == ty &&
                    BinaryenExpressionGetType(f) == ty) {
                    if (!SAFE_REALLOC_ARRAY(if_nodes, if_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(if_parents, if_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(if_parent_idx, if_cnt, BinaryenIndex)) {
                        free(child);
                        free(if_nodes); free(if_parents); free(if_parent_idx);
                        free(sel_nodes); free(sel_parents); free(sel_parent_idx);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    if_nodes[if_cnt] = child[ind];
                    if_parents[if_cnt] = el;
                    if_parent_idx[if_cnt] = ind;
                    if_cnt++;
                }
            } else if (cid == BinaryenSelectId()) {
                BinaryenExpressionRef cond = BinaryenSelectGetCondition(child[ind]);
                BinaryenExpressionRef t = BinaryenSelectGetIfTrue(child[ind]);
                BinaryenExpressionRef f = BinaryenSelectGetIfFalse(child[ind]);
                BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                if (cond && t && f &&
                    BinaryenExpressionGetType(cond) == BinaryenTypeInt32() &&
                    wasm_type_is_simple_numeric(ty) &&
                    BinaryenExpressionGetType(t) == ty &&
                    BinaryenExpressionGetType(f) == ty) {
                    if (!SAFE_REALLOC_ARRAY(sel_nodes, sel_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(sel_parents, sel_cnt, BinaryenExpressionRef) ||
                        !SAFE_REALLOC_ARRAY(sel_parent_idx, sel_cnt, BinaryenIndex)) {
                        free(child);
                        free(if_nodes); free(if_parents); free(if_parent_idx);
                        free(sel_nodes); free(sel_parents); free(sel_parent_idx);
                        if (work.element_prealloc_buf[0].next) {
                            LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                        }
                        return 0;
                    }
                    sel_nodes[sel_cnt] = child[ind];
                    sel_parents[sel_cnt] = el;
                    sel_parent_idx[sel_cnt] = ind;
                    sel_cnt++;
                }
            }
        }

        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    bool can_if = (if_cnt > 0);
    bool can_sel = (sel_cnt > 0);
    if (!can_if && !can_sel) {
        free(if_nodes); free(if_parents); free(if_parent_idx);
        free(sel_nodes); free(sel_parents); free(sel_parent_idx);
        return 0;
    }

    bool do_if_to_sel = false;
    if (can_if && can_sel) {
        do_if_to_sel = (rand_below(afl, 2) == 0);
    } else {
        do_if_to_sel = can_if;
    }

    if (do_if_to_sel) {

        BinaryenIndex pick = rand_below(afl, if_cnt);
        BinaryenExpressionRef node = if_nodes[pick];
        BinaryenExpressionRef parent = if_parents[pick];
        BinaryenIndex idx = if_parent_idx[pick];

        free(if_nodes); free(if_parents); free(if_parent_idx);
        free(sel_nodes); free(sel_parents); free(sel_parent_idx);

        BinaryenExpressionRef cond = BinaryenIfGetCondition(node);
        BinaryenExpressionRef t = BinaryenIfGetIfTrue(node);
        BinaryenExpressionRef f = BinaryenIfGetIfFalse(node);
        BinaryenType ty = BinaryenExpressionGetType(node);

        if (!cond || !t || !f) return 0;
        if (!wasm_type_is_simple_numeric(ty)) return 0;

        BinaryenExpressionRef sel = BinaryenSelect(mod, cond, t, f, ty);
        if (sel == NULL) return 0;

        if (parent == NULL) {
            BinaryenFunctionSetBody(func, sel);
        } else {
            wasm_set_children_expr(parent, sel, idx);
        }

        return 1;

    } else {

        BinaryenIndex pick = rand_below(afl, sel_cnt);
        BinaryenExpressionRef node = sel_nodes[pick];
        BinaryenExpressionRef parent = sel_parents[pick];
        BinaryenIndex idx = sel_parent_idx[pick];

        free(if_nodes); free(if_parents); free(if_parent_idx);
        free(sel_nodes); free(sel_parents); free(sel_parent_idx);

        BinaryenExpressionRef cond = BinaryenSelectGetCondition(node);
        BinaryenExpressionRef t = BinaryenSelectGetIfTrue(node);
        BinaryenExpressionRef f = BinaryenSelectGetIfFalse(node);
        BinaryenType ty = BinaryenExpressionGetType(node);

        if (!cond || !t || !f) return 0;
        if (!wasm_type_is_simple_numeric(ty)) return 0;

        BinaryenExpressionRef ife = BinaryenIf(mod, cond, t, f);
        if (ife == NULL) return 0;

        if (parent == NULL) {
            BinaryenFunctionSetBody(func, ife);
        } else {
            wasm_set_children_expr(parent, ife, idx);
        }

        return 1;

    }

}

u32 wasm_bounded_loop_wrap_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    if (data == NULL || data->afl == NULL || mod == NULL) return 0;

    afl_state_t* afl = data->afl;
    BinaryenFunctionRef func = wasm_pick_function_with_body(data, mod);
    if (func == NULL) return 0;

    BinaryenExpressionRef body = BinaryenFunctionGetBody(func);
    if (body == NULL) return 0;

    BinaryenExpressionRef* candidates = NULL;
    BinaryenExpressionRef* parents = NULL;
    BinaryenIndex* parent_idx = NULL;
    BinaryenIndex num = 0;

    list_t work;
    memset(&work, 0, sizeof(work));
    list_append(&work, body);

    LIST_FOREACH(&work, struct BinaryenExpression, {

        if (el == body) {
            BinaryenType ty = BinaryenExpressionGetType(el);
            if ((ty == BinaryenTypeNone() || wasm_type_is_simple_numeric(ty)) &&
                ty != BinaryenTypeUnreachable() &&
                wasm_fragment_safe_for_insertion(el)) {
                if (!SAFE_REALLOC_ARRAY(candidates, num, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_idx, num, BinaryenIndex)) {
                    free(candidates); free(parents); free(parent_idx);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num] = el;
                parents[num] = NULL;
                parent_idx[num] = (BinaryenIndex)-1;
                num++;
            }
        }

        BinaryenIndex size = 0;
        BinaryenExpressionRef* child = NULL;
        size = wasm_get_children_expr(el, &child);
        for (BinaryenIndex ind = 0; ind < size; ind++) {
            if (!child[ind]) continue;
            list_append(&work, child[ind]);

            BinaryenType ty = BinaryenExpressionGetType(child[ind]);
            if ((ty == BinaryenTypeNone() || wasm_type_is_simple_numeric(ty)) &&
                ty != BinaryenTypeUnreachable() &&
                wasm_fragment_safe_for_insertion(child[ind])) {
                if (!SAFE_REALLOC_ARRAY(candidates, num, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parents, num, BinaryenExpressionRef) ||
                    !SAFE_REALLOC_ARRAY(parent_idx, num, BinaryenIndex)) {
                    free(child);
                    free(candidates); free(parents); free(parent_idx);
                    if (work.element_prealloc_buf[0].next) {
                        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
                    }
                    return 0;
                }
                candidates[num] = child[ind];
                parents[num] = el;
                parent_idx[num] = ind;
                num++;
            }
        }
        free(child);

        if (el_box->next != next) next = el_box->next;
        LIST_REMOVE_CURRENT_EL_IN_FOREACH();

    });

    if (work.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&work, struct BinaryenExpression, {});
    }

    if (num == 0) {
        free(candidates); free(parents); free(parent_idx);
        return 0;
    }

    BinaryenIndex pick = rand_below(afl, num);
    BinaryenExpressionRef target = candidates[pick];
    BinaryenExpressionRef parent = parents[pick];
    BinaryenIndex idx = parent_idx[pick];
    free(candidates); free(parents); free(parent_idx);

    BinaryenType ty = BinaryenExpressionGetType(target);
    if (ty == BinaryenTypeUnreachable()) return 0;
    if (!(ty == BinaryenTypeNone() || wasm_type_is_simple_numeric(ty))) return 0;

    BinaryenIndex cnt = BinaryenFunctionAddVar(func, BinaryenTypeInt32());
    BinaryenIndex tmp = (BinaryenIndex)-1;
    if (ty != BinaryenTypeNone()) {
        tmp = BinaryenFunctionAddVar(func, ty);
    }

    u32 iters = 1 + rand_below(afl, 3);
    BinaryenExpressionRef set_cnt =
        BinaryenLocalSet(mod, cnt, BinaryenConst(mod, BinaryenLiteralInt32((int32_t)iters)));
    if (set_cnt == NULL) return 0;

    BinaryenExpressionRef one = BinaryenConst(mod, BinaryenLiteralInt32(1));
    if (one == NULL) return 0;
    BinaryenExpressionRef sub =
        BinaryenBinary(mod, BinaryenSubInt32(), BinaryenLocalGet(mod, cnt, BinaryenTypeInt32()), one);
    if (sub == NULL) return 0;
    BinaryenExpressionRef dec_cnt = BinaryenLocalSet(mod, cnt, sub);
    if (dec_cnt == NULL) return 0;

    const char* loop_label = wasm_find_available_name(data);
    if (loop_label == NULL) return 0;

    BinaryenExpressionRef br_if =
        BinaryenBreak(mod, loop_label, BinaryenLocalGet(mod, cnt, BinaryenTypeInt32()), NULL);
    if (br_if == NULL) return 0;

    BinaryenExpressionRef stmt = NULL;
    if (ty == BinaryenTypeNone()) {
        stmt = target;
    } else {
        stmt = BinaryenLocalSet(mod, tmp, target);
    }
    if (stmt == NULL) return 0;

    BinaryenExpressionRef loop_children[3];
    loop_children[0] = stmt;
    loop_children[1] = dec_cnt;
    loop_children[2] = br_if;
    BinaryenExpressionRef loop_body =
        BinaryenBlock(mod, NULL, loop_children, 3, BinaryenTypeNone());
    if (loop_body == NULL) return 0;

    BinaryenExpressionRef loop = BinaryenLoop(mod, loop_label, loop_body);
    if (loop == NULL) return 0;

    if (ty == BinaryenTypeNone()) {

        BinaryenExpressionRef outer_children[2];
        outer_children[0] = set_cnt;
        outer_children[1] = loop;
        BinaryenExpressionRef outer = BinaryenBlock(mod, NULL, outer_children, 2, BinaryenTypeNone());
        if (outer == NULL) return 0;

        if (parent == NULL) {
            BinaryenFunctionSetBody(func, outer);
        } else {
            wasm_set_children_expr(parent, outer, idx);
        }
        BinaryenExpressionFinalize(outer);
        return 1;

    } else {

        BinaryenExpressionRef get_tmp = BinaryenLocalGet(mod, tmp, ty);
        if (get_tmp == NULL) return 0;

        BinaryenExpressionRef outer_children[3];
        outer_children[0] = set_cnt;
        outer_children[1] = loop;
        outer_children[2] = get_tmp;
        BinaryenExpressionRef outer = BinaryenBlock(mod, NULL, outer_children, 3, ty);
        if (outer == NULL) return 0;

        if (parent == NULL) {
            BinaryenFunctionSetBody(func, outer);
        } else {
            wasm_set_children_expr(parent, outer, idx);
        }
        BinaryenExpressionFinalize(outer);
        return 1;

    }

}

u32 wasm_interest_values_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    afl_state_t* afl = data->afl;
    u32 cur_cnt = 0, max_cnt = rand_below(afl, DEFAULT_MUTATION_MAX) + 1;
    list_t child_node_list;
    memset(&child_node_list, 0, sizeof(list_t));
    u32* func_shuffle = NULL;

    u32 numFuncs = BinaryenGetNumFunctions(mod);
    if (numFuncs > 0) {

        func_shuffle = malloc(sizeof(u32) * numFuncs);
        if (func_shuffle) {

            for (u32 i = 0; i < numFuncs; i++) func_shuffle[i] = i;
            fisher_yates_shuffle(afl, func_shuffle, numFuncs);

        }

    }

    for (BinaryenIndex i = 0; i < numFuncs; i++) {

        BinaryenIndex idx = func_shuffle ? func_shuffle[i] : i;
        BinaryenFunctionRef   func = BinaryenGetFunctionByIndex(mod, idx);
        BinaryenExpressionRef body = BinaryenFunctionGetBody(func);

        if (!body) continue;

        list_append(&child_node_list, body);
        LIST_FOREACH(&child_node_list, struct BinaryenExpression, {

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;

            if (BinaryenExpressionGetId(el) == BinaryenConstId() && rand_below(afl, 6) == 0) {

                BinaryenType type = BinaryenExpressionGetType(el);

                if (type == BinaryenTypeInt32()) {

                    int32_t new_val = interesting_32[rand_below(afl, sizeof(interesting_32) / sizeof(int32_t))];
                    BinaryenConstSetValueI32(el, new_val);

                } else if (type == BinaryenTypeInt64()) {
                    
                    int64_t new_val = interesting_64[rand_below(afl, sizeof(interesting_64) / sizeof(int64_t))];
                    BinaryenConstSetValueI64(el, new_val);

                } else if (type == BinaryenTypeFloat32()) {

                    int32_t new_val = interesting_f32[rand_below(afl, sizeof(interesting_f32) / sizeof(int32_t))];
                    struct BinaryenLiteral new_val_lit = BinaryenLiteralFloat32Bits(new_val);
                    BinaryenConstSetValueF32(el, new_val_lit.f32);

                } else if (type == BinaryenTypeFloat64()) {

                    int64_t new_val = interesting_f64[rand_below(afl, sizeof(interesting_f64) / sizeof(int64_t))];
                    struct BinaryenLiteral new_val_lit = BinaryenLiteralFloat64Bits(new_val);
                    BinaryenConstSetValueF64(el, new_val_lit.f64);

                }
#ifndef DISABLE_FIXED_WIDTH_SIMD
                else if (type == BinaryenTypeVec128()) {

                    uint8_t new_val[16];                    
                    switch (rand_below(afl, 4)) {

                        case 0: /* INTERESTING_I64 + INTERESTING_F64 */
                        {
                            uint64_t* new_val_64 = (uint64_t*)new_val;
                            new_val_64[0] = (uint64_t)interesting_64[rand_below(afl, sizeof(interesting_64) / sizeof(int64_t))];
                            new_val_64[1] = (uint64_t)interesting_f64[rand_below(afl, sizeof(interesting_f64) / sizeof(int64_t))];
                            break;
                        }                        

                        case 1: /* INTERESTING_I32 + INTERESTING_F32 + INTERESTING_I32 + INTERESTING_F32 */
                        {
                            uint32_t* new_val_32 = (uint32_t*)new_val;
                            new_val_32[0] = (uint32_t)interesting_32[rand_below(afl, sizeof(interesting_32) / sizeof(int32_t))];
                            new_val_32[1] = (uint32_t)interesting_f32[rand_below(afl, sizeof(interesting_f32) / sizeof(int32_t))];
                            new_val_32[2] = (uint32_t)interesting_32[rand_below(afl, sizeof(interesting_32) / sizeof(int32_t))];
                            new_val_32[3] = (uint32_t)interesting_f32[rand_below(afl, sizeof(interesting_f32) / sizeof(int32_t))];
                            break;
                        }

                        case 2: /* INTERESTING_I16 * 8 */
                        {
                            uint16_t* new_val_16 = (uint16_t*)new_val;
                            for (int ind = 0; ind < 8; ind++)
                                new_val_16[ind] = (uint16_t)interesting_16[rand_below(afl, sizeof(interesting_16) / sizeof(int16_t))];
                            break;
                        }

                        case 3: /* INTERESTING_I8 * 16 */
                        {
                            for (int ind = 0; ind < 16; ind++)
                                new_val[ind] = (uint8_t)interesting_8[rand_below(afl, sizeof(interesting_8) / sizeof(int8_t))];
                            break;
                        }

                    }

                    BinaryenConstSetValueV128(el, new_val);

                }
#endif

                cur_cnt++;
                
            }

            if (cur_cnt >= max_cnt) goto final;
            
            size = wasm_get_children_expr(el, &child);
            for (BinaryenIndex ind = 0; ind < size; ind++)
                if (child[ind]) list_append(&child_node_list, child[ind]);
            
            if (el_box->next != next)
                next = el_box->next;
            
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
            free(child);

        })

    }

final:
    free(func_shuffle);
    if (child_node_list.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&child_node_list, struct BinaryenExpression, {});
    }
    return cur_cnt;
}


u32 wasm_operators_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    afl_state_t* afl = data->afl;
    u32 cur_cnt = 0, max_cnt = rand_below(afl, OPERATOR_MUTATION_MAX) + 1;
    list_t child_node_list;
    memset(&child_node_list, 0, sizeof(list_t));
    u32* func_shuffle = NULL;

    u32 numFuncs = BinaryenGetNumFunctions(mod);
    if (numFuncs > 0) {

        func_shuffle = malloc(sizeof(u32) * numFuncs);
        if (func_shuffle) {

            for (u32 i = 0; i < numFuncs; i++) func_shuffle[i] = i;
            fisher_yates_shuffle(afl, func_shuffle, numFuncs);

        }

    }

    for (BinaryenIndex i = 0; i < numFuncs; i++) {

        BinaryenIndex idx = func_shuffle ? func_shuffle[i] : i;
        BinaryenFunctionRef   func = BinaryenGetFunctionByIndex(mod, idx);
        BinaryenExpressionRef body = BinaryenFunctionGetBody(func);

        /* Skip functions with no body (e.g., imported functions) */
        if (!body) continue;

        u8 whether_root_node = 1;
        list_append(&child_node_list, body);
        LIST_FOREACH(&child_node_list, struct BinaryenExpression, {

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);

            if (whether_root_node) {
                InstrTy instr_ty  = wasm_get_instr_type(el);
                s32     index_grp = wasm_find_instr_grps(data, instr_ty);

                if (index_grp != -1 && data->instr_grps[index_grp].num_inst > 1 &&
                    rand_below(afl, 10) == 0) {

                    u32      selected;
                    InstrTy  new_instr_ty;
                    InstrGrp instr_grp = data->instr_grps[index_grp];

                    /* Add max attempts to avoid infinite loop if all instructions have
                       the same hash. */
                    u32 max_attempts = instr_grp.num_inst * 2;
                    u32 attempts = 0;
                    do {
                        selected = rand_below(afl, instr_grp.num_inst);
                        new_instr_ty = instr_grp.groups[selected];
                        attempts++;
                    } while (new_instr_ty.hash_value == instr_ty.hash_value &&
                             attempts < max_attempts);

                    /* If we couldn't find a different instruction, skip this mutation
                       but still advance the LIST_FOREACH iterator. */
                    if (new_instr_ty.hash_value != instr_ty.hash_value) {

                        /* If the old and new instruction have same expression type, then
                           we can make a shortcut that does not require additional
                           generation. */
                        if (new_instr_ty.expr_id == instr_ty.expr_id) {

                            wasm_substitute_expr_fields(afl, el, new_instr_ty);

                        } else {

                            /* We can safely assume here that each child node produces
                               exactly one primitive type instead of multi-value type. */
                            BinaryenExpressionRef new_expr =
                                wasm_generate_one_simple_expr(afl, mod, new_instr_ty,
                                                              child, size);
                            BinaryenFunctionSetBody(func, new_expr);
                            el = new_expr;

                        }

                        cur_cnt++;

                    }

                }

                whether_root_node = 0;
            }

            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) {

                    InstrTy instr_ty  = wasm_get_instr_type(child[ind]);
                    s32     index_grp = wasm_find_instr_grps(data, instr_ty);

                    if (index_grp != -1 && data->instr_grps[index_grp].num_inst > 1 &&
                        rand_below(afl, 10) == 0) {

                        u32      selected;
                        InstrTy  new_instr_ty;
                        InstrGrp instr_grp = data->instr_grps[index_grp];

                        /* Add max attempts to avoid infinite loop if all instructions
                           have the same hash. */
                        u32 max_attempts = instr_grp.num_inst * 2;
                        u32 attempts = 0;
                        do {
                            selected = rand_below(afl, instr_grp.num_inst);
                            new_instr_ty = instr_grp.groups[selected];
                            attempts++;
                        } while (new_instr_ty.hash_value == instr_ty.hash_value &&
                                 attempts < max_attempts);

                        /* If we couldn't find a different instruction, skip this mutation
                           but still enqueue the child for further traversal. */
                        if (new_instr_ty.hash_value != instr_ty.hash_value) {

                            if (new_instr_ty.expr_id == instr_ty.expr_id) {

                                wasm_substitute_expr_fields(afl, child[ind],
                                                            new_instr_ty);

                            } else {

                                BinaryenIndex          size_desc = 0;
                                BinaryenExpressionRef *descendant = NULL;
                                size_desc =
                                    wasm_get_children_expr(child[ind], &descendant);

                                BinaryenExpressionRef new_expr =
                                    wasm_generate_one_simple_expr(afl, mod,
                                                                  new_instr_ty,
                                                                  descendant,
                                                                  size_desc);
                                wasm_set_children_expr(el, new_expr, ind);
                                child[ind] = new_expr;
                                free(descendant);

                            }

                            cur_cnt++;

                        }

                    }

                    if (child[ind]) {
                        list_append(&child_node_list, child[ind]);
                    }
                }
            }

            if (el_box->next != next)
                next = el_box->next;
            
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
            free(child);

            if (cur_cnt >= max_cnt) goto final;

        })

    }

final:
    free(func_shuffle);
    if (child_node_list.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&child_node_list, struct BinaryenExpression, {});
    }
    return cur_cnt;

}

u32 wasm_call_target_function_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    afl_state_t* afl = data->afl;
    u32 cur_cnt = 0, max_cnt = rand_below(afl, CALL_MUTATION_MAX) + 1;
    list_t child_node_list;
    memset(&child_node_list, 0, sizeof(list_t));
    u32* func_shuffle = NULL;

    u32 numFuncs = BinaryenGetNumFunctions(mod);
    if (numFuncs > 0) {

        func_shuffle = malloc(sizeof(u32) * numFuncs);
        if (func_shuffle) {

            for (u32 i = 0; i < numFuncs; i++) func_shuffle[i] = i;
            fisher_yates_shuffle(afl, func_shuffle, numFuncs);

        }

    }

    for (BinaryenIndex i = 0; i < numFuncs; i++) {

        BinaryenIndex idx = func_shuffle ? func_shuffle[i] : i;
        BinaryenFunctionRef   func = BinaryenGetFunctionByIndex(mod, idx);
        BinaryenExpressionRef body = BinaryenFunctionGetBody(func);

        /* Skip functions with no body (e.g., imported functions) */
        if (!body) continue;

        u8 whether_root_node = 1;
        list_append(&child_node_list, body);
        LIST_FOREACH(&child_node_list, struct BinaryenExpression, {

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);

            if (whether_root_node) {
                BinaryenType ty = BinaryenExpressionGetType(el);
                BinaryenExpressionId id = BinaryenExpressionGetId(el);
                
                if (id == BinaryenCallId() && rand_below(afl, 6) == 0) {

                    const char* cur_func_name = BinaryenCallGetTarget(el);
                    if (cur_func_name) {
                        BinaryenFunctionRef cur_func = BinaryenGetFunction(mod, cur_func_name);
                        if (cur_func) {
                            BinaryenType param_type  = wasm_simplify_type(BinaryenFunctionGetParams(cur_func));
                            BinaryenType result_type = wasm_simplify_type(BinaryenFunctionGetResults(cur_func));

                            BinaryenIndex matches = 0;
                            BinaryenFunctionRef* matched_funcs = NULL;
                            matches = wasm_find_matching_funcs(mod, param_type, result_type, &matched_funcs, false);

                            const char* new_func_name = NULL;
                            if (matches >= 2) {
                                u32 max_attempts = matches * 2;
                                u32 attempts = 0;
                                do {
                                    BinaryenIndex selected = rand_below(afl, matches);
                                    new_func_name = BinaryenFunctionGetName(matched_funcs[selected]);
                                    attempts++;
                                } while (!strcmp(new_func_name, cur_func_name) && attempts < max_attempts);

                                if (!strcmp(new_func_name, cur_func_name)) {
                                    new_func_name = wasm_generate_one_func(data, mod, param_type, result_type);
                                }
                            } else {
                                new_func_name = wasm_generate_one_func(data, mod, param_type, result_type);
                            }

                            if (new_func_name) {
                                BinaryenCallSetTarget(el, new_func_name);
                                cur_cnt++;
                            }
                            free(matched_funcs);
                        }
                    }

                } else if (id == BinaryenCallIndirectId() && rand_below(afl, 6) == 0) {
                    
                    BinaryenType param_type  = wasm_simplify_type(BinaryenCallIndirectGetParams(el));
                    BinaryenType result_type = wasm_simplify_type(BinaryenCallIndirectGetResults(el));
                    
                    BinaryenIndex matches = 0;
                    BinaryenFunctionRef* matched_funcs = NULL;
                    matches = wasm_find_matching_funcs(mod, param_type, result_type, &matched_funcs, false);

                    const char* new_func_name = NULL;
                    if (matches >= 2) {
                        BinaryenIndex selected = rand_below(afl, matches);
                        new_func_name = BinaryenFunctionGetName(matched_funcs[selected]);
                    } else {
                        new_func_name = wasm_generate_one_func(data, mod, param_type, result_type);
                    }

                    if (!new_func_name) {
                        free(matched_funcs);
                        goto after_call_indirect_root;
                    }

                    BinaryenIndex new_local = BinaryenFunctionAddVar(func, BinaryenTypeInt32());
                    BinaryenExpressionRef local_set = BinaryenLocalSet(mod, new_local, BinaryenCallIndirectGetTarget(el));
                    BinaryenExpressionRef local_get = BinaryenLocalGet(mod, new_local, BinaryenTypeInt32());

                    BinaryenCallIndirectSetTarget(el, BinaryenExpressionCopy(local_get, mod));
                    BinaryenExpressionRef func_ref  = BinaryenRefFunc(mod, new_func_name, BinaryenTypeFuncref());
                    BinaryenExpressionRef table_set = BinaryenTableSet(mod, BinaryenCallIndirectGetTable(el), local_get, func_ref);
                    BinaryenExpressionFinalize(el);

                    BinaryenExpressionRef* new_body = calloc(3, sizeof(BinaryenExpressionRef));
                    new_body[0] = local_set; new_body[1] = table_set; new_body[2] = el;

                    BinaryenExpressionRef block = NULL;
                    if (ty == BinaryenTypeUnreachable())
                        block = BinaryenBlock(mod, NULL, new_body, 3, BinaryenTypeUnreachable());
                    else
                        block = BinaryenBlock(mod, NULL, new_body, 3, result_type);

                    BinaryenFunctionSetBody(func, block);
                    free(matched_funcs);
                    free(new_body);
                    cur_cnt++;

                }

after_call_indirect_root:
                whether_root_node = 0;
            }

            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) {
                    BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                    BinaryenExpressionId id = BinaryenExpressionGetId(child[ind]);

                    if (id == BinaryenCallId() && rand_below(afl, 6) == 0) {

                        const char* cur_func_name = BinaryenCallGetTarget(child[ind]);
                        if (cur_func_name) {
                            BinaryenFunctionRef cur_func = BinaryenGetFunction(mod, cur_func_name);
                            if (cur_func) {
                                BinaryenType param_type  = wasm_simplify_type(BinaryenFunctionGetParams(cur_func));
                                BinaryenType result_type = wasm_simplify_type(BinaryenFunctionGetResults(cur_func));

                                BinaryenIndex matches = 0;
                                BinaryenFunctionRef* matched_funcs = NULL;
                                matches = wasm_find_matching_funcs(mod, param_type, result_type, &matched_funcs, false);

                                const char* new_func_name = NULL;
                                if (matches >= 2) {
                                    u32 max_attempts = matches * 2;
                                    u32 attempts = 0;
                                    do {
                                        BinaryenIndex selected = rand_below(afl, matches);
                                        new_func_name = BinaryenFunctionGetName(matched_funcs[selected]);
                                        attempts++;
                                    } while (!strcmp(new_func_name, cur_func_name) && attempts < max_attempts);

                                    if (!strcmp(new_func_name, cur_func_name)) {
                                        new_func_name = wasm_generate_one_func(data, mod, param_type, result_type);
                                    }
                                } else {
                                    new_func_name = wasm_generate_one_func(data, mod, param_type, result_type);
                                }

                                if (new_func_name) {
                                    BinaryenCallSetTarget(child[ind], new_func_name);
                                    cur_cnt++;
                                }
                                free(matched_funcs);
                            }
                        }

                    } else if (id == BinaryenCallIndirectId() && rand_below(afl, 6) == 0) {

                        BinaryenType param_type  = wasm_simplify_type(BinaryenCallIndirectGetParams(child[ind]));
                        BinaryenType result_type = wasm_simplify_type(BinaryenCallIndirectGetResults(child[ind]));

                        BinaryenIndex matches = 0;
                        BinaryenFunctionRef* matched_funcs = NULL;
                        matches = wasm_find_matching_funcs(mod, param_type, result_type, &matched_funcs, false);

                        const char* new_func_name = NULL;
                        if (matches >= 2) {
                            BinaryenIndex selected = rand_below(afl, matches);
                            new_func_name = BinaryenFunctionGetName(matched_funcs[selected]);
                        } else {
                            new_func_name = wasm_generate_one_func(data, mod, param_type, result_type);
                        }

                        if (!new_func_name) {
                            free(matched_funcs);
                            goto after_call_indirect_child;
                        }

                        BinaryenIndex new_local = BinaryenFunctionAddVar(func, BinaryenTypeInt32());
                        BinaryenExpressionRef local_set = BinaryenLocalSet(mod, new_local, BinaryenCallIndirectGetTarget(child[ind]));
                        BinaryenExpressionRef local_get = BinaryenLocalGet(mod, new_local, BinaryenTypeInt32());

                        BinaryenCallIndirectSetTarget(child[ind], BinaryenExpressionCopy(local_get, mod));
                        BinaryenExpressionRef func_ref  = BinaryenRefFunc(mod, new_func_name, BinaryenTypeFuncref());
                        BinaryenExpressionRef table_set = BinaryenTableSet(mod, BinaryenCallIndirectGetTable(child[ind]), local_get, func_ref);
                        BinaryenExpressionFinalize(child[ind]);

                        BinaryenExpressionRef* new_body = calloc(3, sizeof(BinaryenExpressionRef));
                        new_body[0] = local_set; new_body[1] = table_set; new_body[2] = child[ind];

                        BinaryenExpressionRef block = NULL;
                        if (ty == BinaryenTypeUnreachable())
                            block = BinaryenBlock(mod, NULL, new_body, 3, BinaryenTypeUnreachable());
                        else
                            block = BinaryenBlock(mod, NULL, new_body, 3, result_type);

                        wasm_set_children_expr(el, block, ind);
                        free(matched_funcs);
                        free(new_body);
                        cur_cnt++;

                    }

after_call_indirect_child:
                    list_append(&child_node_list, child[ind]);
                }
            }

            if (el_box->next != next)
                next = el_box->next;
            
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
            free(child);

            if (cur_cnt >= max_cnt) goto final;

        })

    }

final:
    free(func_shuffle);
    if (child_node_list.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&child_node_list, struct BinaryenExpression, {});
    }
    return cur_cnt;

}

u32 wasm_branch_target_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    afl_state_t* afl = data->afl;
    u32 cur_cnt = 0, max_cnt = rand_below(afl, BRANCH_MUTATION_MAX) + 1;
    list_t child_node_list;
    memset(&child_node_list, 0, sizeof(list_t));
    u32* func_shuffle = NULL;

    u32 numFuncs = BinaryenGetNumFunctions(mod);
    if (numFuncs > 0) {

        func_shuffle = malloc(sizeof(u32) * numFuncs);
        if (func_shuffle) {

            for (u32 i = 0; i < numFuncs; i++) func_shuffle[i] = i;
            fisher_yates_shuffle(afl, func_shuffle, numFuncs);

        }

    }

    for (BinaryenIndex i = 0; i < numFuncs; i++) {

        BinaryenIndex idx = func_shuffle ? func_shuffle[i] : i;
        BinaryenFunctionRef   func = BinaryenGetFunctionByIndex(mod, idx);
        BinaryenExpressionRef body = BinaryenFunctionGetBody(func);

        /* Skip functions with no body (e.g., imported functions) */
        if (!body) continue;

        list_append(&child_node_list, body);
        LIST_FOREACH(&child_node_list, struct BinaryenExpression, {

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);

            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) {
                    bool no_match = true;
                    BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                    BinaryenExpressionId id = BinaryenExpressionGetId(child[ind]);

                    if ((id == BinaryenBreakId() || id == BinaryenSwitchId()) && rand_below(afl, 5) == 0) {

                        list_t label_cxt;
                        memset(&label_cxt, 0, sizeof(list_t));
                        wasm_find_available_labels(body, child[ind], &label_cxt);

                        list_t local_cxt;
                        memset(&local_cxt, 0, sizeof(list_t));
                        wasm_find_available_locals(func, &local_cxt);

                        if (id == BinaryenBreakId()) {

                            const char* new_label = NULL;
                            BinaryenType new_type = BinaryenTypeNone();
                            BinaryenType ori_type = BinaryenTypeNone();

                            LIST_FOREACH(&label_cxt, labelCxt, {
                                if (strcmp(el->label_name, BinaryenBreakGetName(child[ind]))) {
                                    if (!new_label || rand_below(afl, 2)) {
                                        new_label = el->label_name;
                                        new_type  = el->label_type;
                                    }
                                } else {
                                    ori_type = el->label_type;
                                }
                            });

                            if (new_label == NULL)
                                goto early_exit;
                            else
                                no_match = false;
 
                            BinaryenBreakSetName(child[ind], new_label);
                            if (BinaryenBreakGetCondition(child[ind])) {

                                u32 num_exprs = 0;
                                BinaryenExpressionRef* block_exprs = NULL;
                                
                                localCxt* ori_local = NULL;
                                BinaryenExpressionRef ori_local_set = NULL;
                                if (ori_type != BinaryenTypeNone()) {

                                    ori_local = calloc(1, sizeof(localCxt));
                                    if (!ori_local) {
                                        goto early_exit;
                                    }
                                    ori_local->pre_added  = false;
                                    ori_local->local_type = ori_type;
                                    ori_local->local_idx  = local_cxt.element_total_count;

                                    ori_local_set = BinaryenLocalSet(mod, ori_local->local_idx,
                                                                     BinaryenBreakGetValue(child[ind]));
                                    list_append(&local_cxt, (void*)ori_local);
                                    list_append(&child_node_list, ori_local_set);

                                    if (!SAFE_REALLOC_ARRAY(block_exprs, num_exprs, BinaryenExpressionRef)) {
                                        free(block_exprs);
                                        goto early_exit;
                                    }
                                    block_exprs[num_exprs++] = ori_local_set;

                                }

                                /*
                                    This is the one case we need to re-finalize expression's result
                                    type, since new branch target may have different stack type.
                                */
                                if (new_type == BinaryenTypeNone()) {
                                    BinaryenBreakSetValue(child[ind], NULL);
                                } else {
                                    BinaryenExpressionRef new_expr = wasm_generate_instr_seqs_base_case(data, mod, new_type,
                                                                                                        &local_cxt, &label_cxt, 1);
                                    BinaryenBreakSetValue(child[ind], new_expr);
                                }
                                BinaryenExpressionFinalize(child[ind]);

                                localCxt* new_local = NULL;
                                BinaryenExpressionRef new_local_set = NULL;
                                if (new_type != BinaryenTypeNone()) {

                                    new_local = calloc(1, sizeof(localCxt));
                                    if (!new_local) {
                                        free(block_exprs);
                                        goto early_exit;
                                    }
                                    new_local->pre_added  = false;
                                    new_local->local_type = new_type;
                                    new_local->local_idx  = local_cxt.element_total_count;
                                    
                                    list_append(&local_cxt, (void*)new_local);
                                    new_local_set = BinaryenLocalSet(mod, new_local->local_idx, child[ind]);

                                    if (!SAFE_REALLOC_ARRAY(block_exprs, num_exprs, BinaryenExpressionRef)) {
                                        free(block_exprs);
                                        goto early_exit;
                                    }
                                    block_exprs[num_exprs++] = new_local_set;

                                } else {

                                    if (!SAFE_REALLOC_ARRAY(block_exprs, num_exprs, BinaryenExpressionRef)) {
                                        free(block_exprs);
                                        goto early_exit;
                                    }
                                    block_exprs[num_exprs++] = child[ind];

                                }

                                if (ori_type != BinaryenTypeNone()) {

                                    if (!SAFE_REALLOC_ARRAY(block_exprs, num_exprs, BinaryenExpressionRef)) {
                                        free(block_exprs);
                                        goto early_exit;
                                    }
                                    block_exprs[num_exprs++] =
                                        BinaryenLocalGet(mod, ori_local->local_idx, ori_local->local_type);

                                }

                                char* blk_label_str = wasm_find_available_name(data);

                                if (ty == BinaryenTypeUnreachable())
                                    child[ind] = BinaryenBlock(mod, blk_label_str, block_exprs, num_exprs, BinaryenTypeUnreachable());
                                else
                                    child[ind] = BinaryenBlock(mod, blk_label_str, block_exprs, num_exprs, ori_type);
                                
                                wasm_set_children_expr(el, child[ind], ind);
                                free(block_exprs);

                            } else {

                                if (new_type == BinaryenTypeNone()) {
                                    BinaryenBreakSetValue(child[ind], NULL);
                                } else {
                                    BinaryenExpressionRef new_expr = wasm_generate_instr_seqs_base_case(data, mod, new_type,
                                                                                                        &local_cxt, &label_cxt, 1);
                                    BinaryenBreakSetValue(child[ind], new_expr);
                                }
                                
                            }

                        }

                        if (id == BinaryenSwitchId()) {

                            u32 strategy = rand_below(afl, 4) + 1;
                            if (strategy == 1 || strategy == 2) {

                                const char*  dft_label = BinaryenSwitchGetDefaultName(child[ind]);
                                BinaryenType ori_type  = BinaryenTypeNone();
                                LIST_FOREACH(&label_cxt, labelCxt, {
                                    if (!strcmp(el->label_name, dft_label)) ori_type = el->label_type;
                                });

                                const char*  new_label = NULL;
                                LIST_FOREACH(&label_cxt, labelCxt, {
                                    if (el->label_type == ori_type) {
                                        if (!new_label || rand_below(afl, 2)) new_label = el->label_name;
                                    }
                                });

                                BinaryenIndex num_names = BinaryenSwitchGetNumNames(child[ind]);
                                if (strategy == 1) {

                                    if (num_names == 0) {
                                        BinaryenSwitchAppendName(child[ind], new_label);
                                    } else {
                                        BinaryenIndex selected = rand_below(afl, num_names + 1);
                                        if (selected == num_names) {
                                            BinaryenSwitchAppendName(child[ind], new_label);
                                        } else {
                                            BinaryenSwitchInsertNameAt(child[ind], selected, new_label);
                                        }
                                    }

                                } else {

                                    if (num_names == 0) {
                                        BinaryenSwitchSetDefaultName(child[ind], new_label);
                                    } else {
                                        BinaryenIndex selected = rand_below(afl, num_names + 1);
                                        if (selected == num_names) {
                                            BinaryenSwitchSetDefaultName(child[ind], new_label);
                                        } else {
                                            BinaryenSwitchSetNameAt(child[ind], selected, new_label);
                                        }
                                    }

                                }

                                no_match = false;
                                list_append(&child_node_list, child[ind]);

                            } else if (strategy == 3) {

                                BinaryenIndex num_names = BinaryenSwitchGetNumNames(child[ind]);
                                if (num_names != 0) {
                                    BinaryenIndex selected = rand_below(afl, num_names);
                                    BinaryenSwitchRemoveNameAt(child[ind], selected);

                                    no_match = false;
                                    list_append(&child_node_list, child[ind]);
                                }

                            } else {

                                const char*  dft_label = BinaryenSwitchGetDefaultName(child[ind]);
                                BinaryenType ori_type  = BinaryenTypeNone();
                                LIST_FOREACH(&label_cxt, labelCxt, {
                                    if (!strcmp(el->label_name, dft_label)) ori_type = el->label_type;
                                })

                                BinaryenType new_type  = ori_type;
                                LIST_FOREACH(&label_cxt, labelCxt, {
                                    if (el->label_type != ori_type) {
                                        if (new_type == ori_type || rand_below(afl, 2)) new_type = el->label_type;
                                    }
                                })

                                if (new_type == ori_type)
                                    goto early_exit;
                                else
                                    no_match = false;

                                u32 num_new_labels = 0;
                                const char* *new_labels = NULL;
                                LIST_FOREACH(&label_cxt, labelCxt, {
                                    if (el->label_type == new_type) {
                                        if (!SAFE_REALLOC_ARRAY(new_labels, num_new_labels, const char*)) {
                                            free(new_labels);
                                            goto early_exit;
                                        }
                                        new_labels[num_new_labels++] = el->label_name;
                                    }
                                })

                                u32 num_cands = rand_below(afl, 10) + 1;
                                const char** candidates =
                                    malloc(sizeof(const char*) * num_cands);
                                if (!candidates) {

                                    free(new_labels);
                                    goto early_exit;

                                }
                                for (u32 i = 0; i < num_cands; i++) {
                                    u32 selected = rand_below(afl, num_new_labels);
                                    candidates[i] = new_labels[selected];
                                }
                                const char* defaults =
                                    new_labels[rand_below(afl, num_new_labels)];

                                BinaryenExpressionRef new_val  = NULL;
                                if (new_type != BinaryenTypeNone())
                                    new_val = wasm_generate_instr_seqs_base_case(
                                        data, mod, new_type, &local_cxt, &label_cxt, 1);
                                BinaryenExpressionRef ori_cond =
                                    BinaryenSwitchGetCondition(child[ind]);
                                child[ind] = BinaryenSwitch(
                                    mod, candidates, num_cands, defaults, ori_cond, new_val);
                                wasm_set_children_expr(el, child[ind], ind);

                                list_append(&child_node_list, ori_cond);
                                free(candidates);
                                free(new_labels);

                            }

                        }

                    early_exit:

                        if (local_cxt.element_total_count > 0) {
                            LIST_FOREACH(&local_cxt, localCxt, {
                                if (!el->pre_added) BinaryenFunctionAddVar(func, el->local_type);
                            })
                        }

                        if (!no_match) cur_cnt++;
                        if (local_cxt.element_total_count) LIST_FOREACH_CLEAR(&local_cxt, localCxt, {free(el);});
                        if (label_cxt.element_total_count) LIST_FOREACH_CLEAR(&label_cxt, labelCxt, {free(el);});

                    }

                    if (no_match) list_append(&child_node_list, child[ind]);

                }
            }

            if (el_box->next != next)
                next = el_box->next;
            
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
            free(child);

            if (cur_cnt >= max_cnt) goto final;

        });

    }

final:
    free(func_shuffle);
    if (child_node_list.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&child_node_list, struct BinaryenExpression, {});
    }
    return cur_cnt;

}

u32 wasm_recursive_mutate(wasm_mutator_t* data, BinaryenModuleRef mod) {

    afl_state_t* afl = data->afl;
    u32 cur_cnt = 0, max_cnt = rand_below(afl, RECURSE_MUTATION_MAX) + 1;
    list_t child_node_list;
    memset(&child_node_list, 0, sizeof(list_t));
    u32* func_shuffle = NULL;

    u32 numFuncs = BinaryenGetNumFunctions(mod);
    if (numFuncs > 0) {

        func_shuffle = malloc(sizeof(u32) * numFuncs);
        if (func_shuffle) {

            for (u32 i = 0; i < numFuncs; i++) func_shuffle[i] = i;
            fisher_yates_shuffle(afl, func_shuffle, numFuncs);

        }

    }

    for (BinaryenIndex i = 0; i < numFuncs; i++) {

        BinaryenIndex idx = func_shuffle ? func_shuffle[i] : i;
        BinaryenFunctionRef   func = BinaryenGetFunctionByIndex(mod, idx);
        BinaryenExpressionRef body = BinaryenFunctionGetBody(func);

        /* Skip functions with no body (e.g., imported functions) */
        if (!body) continue;

        u8 whether_root_node = 1;
        list_append(&child_node_list, body);
        LIST_FOREACH(&child_node_list, struct BinaryenExpression, {

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);

            if (whether_root_node) {
                BinaryenType ty = BinaryenExpressionGetType(el);
                BinaryenExpressionId id = BinaryenExpressionGetId(el);

                if ((id == BinaryenBlockId() || id == BinaryenLoopId() || id == BinaryenIfId())
                    && rand_below(afl, 8) == 0) {

                    u32 wrapper = rand_below(afl, 3);
                    if (wrapper == 0 || wrapper == 1) {

                        char* label_str = wasm_find_available_name(data);

                        BinaryenExpressionRef new_expr = NULL;
                        if (wrapper == 0) {
                            new_expr = BinaryenBlock(mod, label_str, &el, 1, ty);
                        } else {
                            new_expr = BinaryenLoop(mod, label_str, el);
                        }

                        BinaryenFunctionSetBody(func, new_expr);

                    } else {

                        BinaryenExpressionRef cond_expr = BinaryenConst(mod, BinaryenLiteralInt32(1));

                        ty = wasm_simplify_type(ty);
                        BinaryenExpressionRef false_expr = NULL;
                        if (ty == BinaryenTypeUnreachable()) {
                            false_expr = BinaryenUnreachable(mod);
                        } else {
                            u32 num_types = BinaryenTypeArity(ty);

                            if (num_types == 0) {
                                false_expr = BinaryenNop(mod);
                            } else {
                                BinaryenType* types = malloc(sizeof(BinaryenType) * num_types);
                                BinaryenExpressionRef* type_exprs =
                                    malloc(sizeof(BinaryenExpressionRef) * num_types);

                                if (!types || !type_exprs) {

                                    free(types);
                                    free(type_exprs);
                                    goto final;

                                }

                                BinaryenTypeExpand(ty, types);

                                for (u32 ii = 0; ii < num_types; ii++) {
                                    InstrTy inst; memset(&inst, 0, sizeof(InstrTy));

                                    if (types[ii] == BinaryenTypeExternref()) {
                                        FILL_INSTR_TYPE_OPD(inst, BinaryenRefNullId(), types[ii]);
                                    } else if (types[ii] == BinaryenTypeFuncref()) {
                                        FILL_INSTR_TYPE_OPD(
                                            inst,
                                            rand_below(afl, 2) ? BinaryenRefNullId()
                                                               : BinaryenRefFuncId(),
                                            types[ii]);
                                    } else {
                                        FILL_INSTR_TYPE_OPD(inst, BinaryenConstId(), types[ii]);
                                    }

                                    type_exprs[ii] =
                                        wasm_generate_one_simple_expr(afl, mod, inst, NULL, 0);
                                }

                                if (num_types > 1) {
                                    false_expr = BinaryenTupleMake(mod, type_exprs, num_types);
                                } else {
                                    false_expr = type_exprs[0];
                                }

                                free(type_exprs);
                                free(types);

                            }
                        }

                        BinaryenExpressionRef new_expr = BinaryenIf(mod, cond_expr, el, false_expr);
                        BinaryenFunctionSetBody(func, new_expr);

                    }

                    cur_cnt++;

                }

                whether_root_node = 0;
            }

            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) {
                    BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                    BinaryenExpressionId id = BinaryenExpressionGetId(child[ind]);

                    if ((id == BinaryenBlockId() || id == BinaryenLoopId() || id == BinaryenIfId())
                        && rand_below(afl, 8) == 0) {

                        u32 wrapper = rand_below(afl, 3);
                        if (wrapper == 0 || wrapper == 1) {
                            
                            char* label_str = wasm_find_available_name(data);

                            BinaryenExpressionRef new_expr = NULL;
                            if (wrapper == 0) {
                                new_expr = BinaryenBlock(mod, label_str, &child[ind], 1, ty);
                            } else {
                                new_expr = BinaryenLoop(mod, label_str, child[ind]);
                            }

                            wasm_set_children_expr(el, new_expr, ind);

                        } else {

                            ty = wasm_simplify_type(ty);
                            BinaryenExpressionRef cond_expr = BinaryenConst(mod, BinaryenLiteralInt32(1));
                            
                            BinaryenExpressionRef false_expr = NULL;
                            if (ty == BinaryenTypeUnreachable()) {
                                false_expr = BinaryenUnreachable(mod);
                            } else {
                                u32 num_types = BinaryenTypeArity(ty);
                                
                                if (num_types == 0) {
                                    false_expr = BinaryenNop(mod);
                                } else {
                                    BinaryenType* types = malloc(sizeof(BinaryenType) * num_types);
                                    BinaryenExpressionRef* type_exprs =
                                        malloc(sizeof(BinaryenExpressionRef) * num_types);

                                    if (!types || !type_exprs) {

                                        free(types);
                                        free(type_exprs);
                                        goto final;

                                    }

                                    BinaryenTypeExpand(ty, types);

                                    for (u32 ii = 0; ii < num_types; ii++) {
                                        InstrTy inst; memset(&inst, 0, sizeof(InstrTy));

                                        if (types[ii] == BinaryenTypeExternref()) {
                                            FILL_INSTR_TYPE_OPD(inst, BinaryenRefNullId(), types[ii]);
                                        } else if (types[ii] == BinaryenTypeFuncref()) {
                                            FILL_INSTR_TYPE_OPD(
                                                inst,
                                                rand_below(afl, 2) ? BinaryenRefNullId()
                                                                   : BinaryenRefFuncId(),
                                                types[ii]);
                                        } else {
                                            FILL_INSTR_TYPE_OPD(inst, BinaryenConstId(), types[ii]);
                                        }
                                        
                                        type_exprs[ii] = wasm_generate_one_simple_expr(
                                            afl, mod, inst, NULL, 0);
                                    }

                                    if (num_types > 1) {
                                        false_expr = BinaryenTupleMake(mod, type_exprs, num_types);
                                    } else {
                                        false_expr = type_exprs[0];
                                    }

                                    free(type_exprs);
                                    free(types);

                                }
                            }

                            BinaryenExpressionRef new_expr = BinaryenIf(mod, cond_expr, child[ind], false_expr);
                            wasm_set_children_expr(el, new_expr, ind);

                        }

                        cur_cnt++;

                    }

                    list_append(&child_node_list, child[ind]);

                }
            }

            if (el_box->next != next)
                next = el_box->next;
            
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
            free(child);

            if (cur_cnt >= max_cnt) goto final;

        });

    }

final:
    free(func_shuffle);
    if (child_node_list.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&child_node_list, struct BinaryenExpression, {});
    }
    return cur_cnt;

}

u32 wasm_splicing_mutate(wasm_mutator_t* data, BinaryenModuleRef mod_1, BinaryenModuleRef mod_2,
                          list_t* fragment_pool) {

    afl_state_t* afl = data->afl;
    u32 cur_ins_cnt = 0, max_ins_cnt = rand_below(afl, SPLICE_INSERT_MUTATION_MAX) + 1;
    u32 cur_ovw_cnt = 0, max_ovw_cnt = rand_below(afl, SPLICE_OVERWRITE_MUTATION_MAX) + 1;
    list_t child_node_list;
    memset(&child_node_list, 0, sizeof(list_t));
    u32* func_shuffle = NULL;

    u32 numFuncs = BinaryenGetNumFunctions(mod_1);
    if (numFuncs > 0) {

        func_shuffle = malloc(sizeof(u32) * numFuncs);
        if (func_shuffle) {

            for (u32 i = 0; i < numFuncs; i++) func_shuffle[i] = i;
            fisher_yates_shuffle(afl, func_shuffle, numFuncs);

        }

    }

    for (BinaryenIndex i = 0; i < numFuncs; i++) {

        BinaryenIndex idx = func_shuffle ? func_shuffle[i] : i;
        BinaryenFunctionRef   func = BinaryenGetFunctionByIndex(mod_1, idx);
        BinaryenExpressionRef body = BinaryenFunctionGetBody(func);

        /* Skip functions with no body (e.g., imported functions) */
        if (!body) continue;

        list_append(&child_node_list, body);
        LIST_FOREACH(&child_node_list, struct BinaryenExpression, {

            BinaryenIndex size = 0;
            BinaryenExpressionRef* child = NULL;
            size = wasm_get_children_expr(el, &child);

            for (BinaryenIndex ind = 0; ind < size; ind++) {
                if (child[ind]) {
                    bool substituted = false;

                    if (rand_below(afl, 10) == 0) {
                        BinaryenType ty = BinaryenExpressionGetType(child[ind]);
                        ty = wasm_simplify_type(ty);

                        fragGrp* group = NULL;
                        if (fragment_pool->element_total_count > 0) {
                            LIST_FOREACH(fragment_pool, fragGrp, {
                                if (el->frag_type == ty) {
                                    group = el;
                                    break;
                                }
                            });
                        }

                        if (group) {
                            u32 selected = rand_below(afl, group->num_frags);
                            Frag new_frag = group->frags[selected];

                            Frag old_frag;
                            old_frag.func = func; old_frag.expr = child[ind];
                            substituted = wasm_splicing_fixup(data, mod_1, mod_2, &old_frag, &new_frag);

                            if (substituted) {
                                wasm_set_children_expr(el, new_frag.expr, ind);
                                cur_ovw_cnt++;
                            }
                        }
                    }

                    if (!substituted) list_append(&child_node_list, child[ind]);
                }
            }

            BinaryenExpressionId id = BinaryenExpressionGetId(el);
            if (id == BinaryenBlockId() && BinaryenBlockGetNumChildren(el) && rand_below(afl, 15) == 0) {
                fragGrp* group = NULL;
                if (fragment_pool->element_total_count > 0) {
                    LIST_FOREACH(fragment_pool, fragGrp, {
                        if (el->frag_type == BinaryenTypeNone()) {
                            group = el;
                            break;
                        }
                    })
                }

                if (group) {
                    u32 selected = rand_below(afl, group->num_frags);
                    Frag new_frag = group->frags[selected];

                    Frag old_frag;
                    u32 ins_idx = rand_below(afl, BinaryenBlockGetNumChildren(el));
                    old_frag.func = func; 
                    old_frag.expr = BinaryenBlockGetChildAt(el, ins_idx);

                    bool success = wasm_splicing_fixup(data, mod_1, mod_2, &old_frag, &new_frag);
                    if (success) {
                        BinaryenBlockInsertChildAt(el, ins_idx, new_frag.expr);
                        cur_ins_cnt++;
                    }
                }
            }

            if (el_box->next != next)
                next = el_box->next;
            
            LIST_REMOVE_CURRENT_EL_IN_FOREACH();
            free(child);

            if (cur_ins_cnt >= max_ins_cnt || cur_ovw_cnt >= max_ovw_cnt) goto final;

        });

    }

final:
    free(func_shuffle);
    if (child_node_list.element_prealloc_buf[0].next) {
        LIST_FOREACH_CLEAR(&child_node_list, struct BinaryenExpression, {});
    }
    return (cur_ins_cnt + cur_ovw_cnt);

}
