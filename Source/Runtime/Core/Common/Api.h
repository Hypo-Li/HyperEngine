#pragma once

#if defined(HYP_RUNTIME_SHARED)
#if defined(_WIN32)
#if defined(HYP_BUILD_RUNTIME)
#define HYP_API __declspec(dllexport)
#else
#define HYP_API __declspec(dllimport)
#endif

#else
#define HYP_API __attribute__((visibility("default")))
#endif
#else
#define HYP_API
#endif

#if defined(HYP_RUNTIME_SHARED) && !defined(_WIN32)
#define HYP_TYPE_API __attribute__((visibility("default")))
#define HYP_LOCAL __attribute__((visibility("hidden")))
#else
#define HYP_TYPE_API
#define HYP_LOCAL
#endif
