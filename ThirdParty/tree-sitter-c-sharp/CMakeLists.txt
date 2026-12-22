# tree-sitter/tree-sitter-c-sharp (MIT) 的生成产物。与 tree-sitter-slang 一样，
# 只编译已 vendor 的 parser/scanner，不在普通工程构建时依赖 tree-sitter CLI 再生成。
add_library(tree-sitter-c-sharp STATIC
    src/parser.c
    src/scanner.c
)

set_target_properties(tree-sitter-c-sharp PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
)

# 生成的 parser/scanner 所需的是语法生成器内部头；运行时公共 API 由 vcpkg 提供。
target_include_directories(tree-sitter-c-sharp PRIVATE src)

find_package(unofficial-tree-sitter CONFIG REQUIRED)
target_link_libraries(tree-sitter-c-sharp PUBLIC unofficial::tree-sitter::tree-sitter)
