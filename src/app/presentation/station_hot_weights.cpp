#include "app/presentation/station_hot_weights.h"

#include <QHash>

namespace {

struct HotStation {
    const char *nameHex;
    int weight;
};

// 以显式 UTF-8 十六进制给出站名，避免不同编译器对无 BOM 源码的编码假设差异。
// 100 = 一线枢纽，90 = 其高铁站/副站，75 = 省会及重点城市，50 = 常见地级市。
constexpr HotStation kHotStations[] = {
    // 100
    {"e58c97e4baac", 100}, {"e4b88ae6b5b7", 100}, {"e5b9bfe5b79e", 100}, {"e6b7b1e59cb3", 100},
    {"e69dade5b79e", 100}, {"e58d97e4baac", 100}, {"e6ada6e6b189", 100}, {"e68890e983bd", 100},
    {"e9878de5ba86", 100}, {"e8a5bfe5ae89", 100}, {"e5a4a9e6b4a5", 100},
    // 90
    {"e58c97e4baace58d97", 90}, {"e58c97e4baace8a5bf", 90}, {"e4b88ae6b5b7e899b9e6a1a5", 90}, {"e5b9bfe5b79ee58d97", 90},
    {"e6b7b1e59cb3e58c97", 90}, {"e69dade5b79ee4b89c", 90}, {"e58d97e4baace58d97", 90}, {"e8a5bfe5ae89e58c97", 90},
    {"e68890e983bde4b89c", 90}, {"e9878de5ba86e58c97", 90}, {"e995bfe6b299e58d97", 90}, {"e98391e5b79ee4b89c", 90},
    {"e5a4a9e6b4a5e58d97", 90}, {"e6b288e998b3e58c97", 90}, {"e6b58ee58d97e8a5bf", 90}, {"e99d92e5b29be58c97", 90},
    {"e58ea6e997a8e58c97", 90}, {"e69886e6988ee58d97", 90},
    // 75
    {"e88b8fe5b79e", 75}, {"e98391e5b79e", 75}, {"e995bfe6b299", 75}, {"e6b58ee58d97", 75},
    {"e99d92e5b29b", 75}, {"e6b288e998b3", 75}, {"e5a4a7e8bf9e", 75}, {"e59388e5b094e6bba8", 75},
    {"e58ea6e997a8", 75}, {"e7a68fe5b79e", 75}, {"e69886e6988e", 75}, {"e5ae81e6b3a2", 75},
    {"e59088e882a5", 75}, {"e58d97e6988c", 75}, {"e5a4aae58e9f", 75}, {"e79fb3e5aeb6e5ba84", 75},
    {"e995bfe698a5", 75}, {"e697a0e994a1", 75}, {"e6b8a9e5b79e", 75}, {"e8b4b5e998b3", 75},
    {"e58d97e5ae81", 75}, {"e6b5b7e58fa3", 75}, {"e585b0e5b79e", 75}, {"e4b98ce9b281e69ca8e9bd90", 75},
    {"e8a5bfe5ae81", 75}, {"e993b6e5b79d", 75}, {"e591bce5928ce6b5a9e789b9", 75}, {"e68b89e890a8", 75},
    // 50
    {"e5b8b8e5b79e", 50}, {"e5be90e5b79e", 50}, {"e6b49be998b3", 50}, {"e78fa0e6b5b7", 50},
    {"e4bd9be5b1b1", 50}, {"e4b89ce88e9e", 50}, {"e59889e585b4", 50}, {"e7bb8de585b4", 50},
    {"e98791e58d8e", 50}, {"e7839fe58fb0", 50}, {"e6bd8de59d8a", 50}, {"e6b784e58d9a", 50},
    {"e59490e5b1b1", 50}, {"e7a7a6e79a87e5b29b", 50}, {"e4bf9de5ae9a", 50}, {"e982afe983b8", 50},
    {"e58c85e5a4b4", 50}, {"e4b889e4ba9a", 50}, {"e6a182e69e97", 50}, {"e4b8bde6b19f", 50},
    {"e5bca0e5aeb6e7958c", 50}, {"e5ae9ce6988c", 50}, {"e8a584e998b3", 50}, {"e6a0aae6b4b2", 50},
    {"e8a1a1e998b3", 50}, {"e683a0e5b79e", 50}, {"e6b195e5a4b4", 50}, {"e6b99be6b19f", 50},
    {"e981b5e4b989", 50},
};

const QHash<QByteArray, int> &hotWeights()
{
    static const QHash<QByteArray, int> table = [] {
        QHash<QByteArray, int> result;
        result.reserve(sizeof(kHotStations) / sizeof(kHotStations[0]));
        for (const HotStation &station : kHotStations) {
            result.insert(QByteArray::fromHex(station.nameHex), station.weight);
        }
        return result;
    }();
    return table;
}

} // namespace

int stationHotWeight(const QByteArray &stationNameUtf8)
{
    return hotWeights().value(stationNameUtf8, 0);
}
