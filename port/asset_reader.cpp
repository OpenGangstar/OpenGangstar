#include "asset_reader.h"
#include "FileSystemBase.h"
#include "IFileStream.h"

#include <memory>
#include <stdexcept>

std::vector<unsigned char> readAsset(FileSystemBase& assets, const std::string& path, uint32_t limit)
{
    const std::unique_ptr<IFileStream> file(assets.openResource(path.c_str()));
    if (!file) throw std::runtime_error("Missing city asset " + path);
    if (!file->size() || file->size() > limit) throw std::runtime_error("Invalid city asset size for " + path);
    std::vector<unsigned char> bytes(static_cast<size_t>(file->size()));
    if (file->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read city asset " + path);
    return bytes;
}
