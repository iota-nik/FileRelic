#include "volume_access.h"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    auto stop = std::make_shared<std::atomic_bool>(false);
    std::string error;
    auto image = filerelic::FileImageSource::open(argv[1], error, stop);
    if (!image) return 1;
    filerelic::PartitionSource partition(*image, 512, 512);
    if (!partition.read(512, 512).ok() || partition.read(511, 2).ok()
        || partition.read(1023, 2).ok()) return 1;
    stop->store(true);
    if (partition.read(512, 1).ok() || filerelic::inspect_image(argv[1], stop).succeeded()) return 1;
    std::cout << "Partition bounds and cancellation honored\n";
    return 0;
}
