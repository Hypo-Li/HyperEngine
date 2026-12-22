add_smart_library(LanguageIntelligence)

# 诊断通过 slangd 子进程完成，tree-sitter 只用于模块内部解析。
target_link_libraries(LanguageIntelligence PUBLIC Engine)
target_link_libraries(LanguageIntelligence PRIVATE tree-sitter-c-sharp tree-sitter-slang)
