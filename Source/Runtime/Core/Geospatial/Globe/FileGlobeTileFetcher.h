#pragma once
#include "GlobeTileAddressTemplate.h"
#include "GlobeTileFetcher.h"

#include <cstdint>

namespace hyp
{
    // 从本地磁盘读瓦片: 用地址模板把瓦片坐标展开成文件路径, 在调用线程上同步读完再回调, 没有网络和并发限制
    class FileGlobeTileFetcher final : public IGlobeTileFetcher
    {
    public:
        explicit FileGlobeTileFetcher(GlobeTileAddressTemplate addressTemplate);

        // 同步读取, 回调在 fetch 返回之前执行, 返回的句柄无效
        Handle fetch(const GlobeTileCoord& coord, Callback callback) override;

        void cancel(Handle handle) override;

        uint32_t getMaxConcurrency() const override;

    private:
        GlobeTileAddressTemplate mAddressTemplate;
    };
}
