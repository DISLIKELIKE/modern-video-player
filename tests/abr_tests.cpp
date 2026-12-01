#include "streaming/adaptive_bitrate_selector.h"

#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void check(const std::vector<vp::streaming::AdaptiveStreamVariant>& variants,
           int bandwidth, double headroom, std::size_t expected, bool fallback) {
    const auto decision = vp::streaming::AdaptiveBitrateSelector::chooseVariant(variants, bandwidth, headroom);
    if (decision.variant_index != expected || decision.fallback_to_lowest != fallback) {
        throw std::runtime_error("ABR边界结果不匹配");
    }
}

}

int main() {
    try {
        std::cout << "[ABR测试][开始] 空输入、选择、回退与参数边界" << std::endl;
        const std::vector<vp::streaming::AdaptiveStreamVariant> variants{
            {"high", 3000}, {"low", 1000}, {"middle", 2000}};
        check({}, 1000, 0.85, 0, false);
        check(variants, 2500, 0.85, 2, false);
        check(variants, 1000, 1.0, 1, false);
        check(variants, -1, 0.85, 1, true);
        check(variants, 100, 0.85, 1, true);
        check(variants, 3000, 2.0, 0, false);
        check(variants, 10000, 0.0, 1, false);
        check({{"invalid", 0}, {"valid", 1000}, {"negative", -10}}, 1500, 1.0, 1, false);
        check({{"invalid", 0}, {"negative", -10}}, 1500, 1.0, 0, true);
        check({{"first", 1000}, {"second", 1000}}, 1500, 1.0, 0, false);
        std::cout << "[ABR测试][完成] 结果=成功；用例=10" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "[ABR测试][失败] 原因=" << error.what() << std::endl;
        return 1;
    }
}