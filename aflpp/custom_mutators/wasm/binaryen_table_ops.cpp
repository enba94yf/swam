#include "binaryen_table_ops.h"

#include <exception>

#if defined(__has_include)
#  if __has_include("wasm-builder.h") && __has_include("wasm.h")
#    include "wasm-builder.h"
#    include "wasm.h"
#    define SWAM_HAVE_BINARYEN_INTERNAL_TABLE_BUILDER 1
#  else
#    define SWAM_HAVE_BINARYEN_INTERNAL_TABLE_BUILDER 0
#  endif
#else
#  define SWAM_HAVE_BINARYEN_INTERNAL_TABLE_BUILDER 0
#endif

extern "C" {

BinaryenExpressionRef swam_BinaryenTableFill(BinaryenModuleRef module,
                                             const char* table_name,
                                             BinaryenExpressionRef dest,
                                             BinaryenExpressionRef value,
                                             BinaryenExpressionRef size) {
    if (module == nullptr || table_name == nullptr) {
        return nullptr;
    }

#if !SWAM_HAVE_BINARYEN_INTERNAL_TABLE_BUILDER
    (void)dest;
    (void)value;
    (void)size;
    return nullptr;
#else
    try {
        wasm::Module* wasm_mod = reinterpret_cast<wasm::Module*>(module);
        wasm::Builder builder(*wasm_mod);

        auto* expr = builder.makeTableFill(wasm::Name(table_name),
                                           reinterpret_cast<wasm::Expression*>(dest),
                                           reinterpret_cast<wasm::Expression*>(value),
                                           reinterpret_cast<wasm::Expression*>(size));
        return reinterpret_cast<BinaryenExpressionRef>(expr);
    } catch (const std::exception&) {
        return nullptr;
    } catch (...) {
        return nullptr;
    }
#endif
}

BinaryenExpressionRef swam_BinaryenTableCopy(BinaryenModuleRef module,
                                             const char* dest_table,
                                             const char* source_table,
                                             BinaryenExpressionRef dest,
                                             BinaryenExpressionRef source,
                                             BinaryenExpressionRef size) {
    if (module == nullptr || dest_table == nullptr || source_table == nullptr) {
        return nullptr;
    }

#if !SWAM_HAVE_BINARYEN_INTERNAL_TABLE_BUILDER
    (void)dest;
    (void)source;
    (void)size;
    return nullptr;
#else
    try {
        wasm::Module* wasm_mod = reinterpret_cast<wasm::Module*>(module);
        wasm::Builder builder(*wasm_mod);

        auto* expr = builder.makeTableCopy(
          reinterpret_cast<wasm::Expression*>(dest),
          reinterpret_cast<wasm::Expression*>(source),
          reinterpret_cast<wasm::Expression*>(size),
          wasm::Name(dest_table),
          wasm::Name(source_table));
        return reinterpret_cast<BinaryenExpressionRef>(expr);
    } catch (const std::exception&) {
        return nullptr;
    } catch (...) {
        return nullptr;
    }
#endif
}

}  // extern "C"
