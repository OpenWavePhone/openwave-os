#include "programs.h"

#include <cstring>

#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

int machine_of(const std::string &target)
{
    if (target == "x86_64-unknown-openwave")
        return x86_64_machine;
    if (target == "aarch64-unknown-openwave")
        return arm64_machine;
    fail("Unsupported target: " + target);
}

bool is_elf(const Path &path)
{
    return !is_link(path) && is_file(path) && beginning(path, 4) == "\x7f" "ELF";
}

namespace {

int header_number(const Path &path, size_t at)
{
    const std::string header = beginning(path, 20);
    if (header.size() < 20 || !starts(header, "\x7f" "ELF\x02\x01"))
        return 0;
    return static_cast<unsigned char>(header[at]) | static_cast<unsigned char>(header[at + 1]) << 8;
}

// The file in memory. Everything read from it is checked against its size.
class Mapped {
public:
    explicit Mapped(const Path &path) : path(path)
    {
        const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        struct stat info;
        if (file < 0 || ::fstat(file, &info))
            fail("Cannot read " + path.string());
        size = size_t(info.st_size);
        void *const memory = size ? ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0) : MAP_FAILED;
        ::close(file);
        if (memory == MAP_FAILED)
            fail("Cannot read " + path.string());
        data = static_cast<const char *>(memory);
    }
    ~Mapped() { ::munmap(const_cast<char *>(data), size); }
    Mapped(const Mapped &) = delete;
    Mapped &operator=(const Mapped &) = delete;

    template<typename Part> Part at(uint64_t offset) const
    {
        if (offset > size || size - offset < sizeof(Part))
            fail("Damaged program file: " + path.string());
        Part part;
        std::memcpy(&part, data + offset, sizeof part);
        return part;
    }

    std::string text(uint64_t offset) const
    {
        const void *const end = offset < size ? std::memchr(data + offset, 0, size - offset) : nullptr;
        if (!end)
            fail("Damaged program file: " + path.string());
        return data + offset;
    }

private:
    Path path;
    const char *data;
    size_t size;
};

} // namespace

int elf_machine(const Path &path)
{
    return header_number(path, 18);
}

int elf_type(const Path &path)
{
    return header_number(path, 16);
}

Elf read_elf(const Path &path)
{
    Elf elf;
    elf.machine = elf_machine(path);
    if (!elf.machine)
        fail("Not a 64-bit program file: " + path.string());
    const Mapped file(path);
    const auto header = file.at<Elf64_Ehdr>(0);
    std::vector<Elf64_Phdr> segments;
    for (unsigned i = 0; i < header.e_phnum; ++i)
        segments.push_back(file.at<Elf64_Phdr>(header.e_phoff + uint64_t(i) * header.e_phentsize));
    const auto offset_of = [&](uint64_t address) -> uint64_t {
        for (const Elf64_Phdr &segment : segments)
            if (segment.p_type == PT_LOAD && address >= segment.p_vaddr && address - segment.p_vaddr < segment.p_filesz)
                return segment.p_offset + (address - segment.p_vaddr);
        fail("Damaged program file: " + path.string());
    };
    for (const Elf64_Phdr &segment : segments) {
        if (segment.p_type == PT_INTERP)
            elf.loader = file.text(segment.p_offset);
        if (segment.p_type != PT_DYNAMIC)
            continue;
        uint64_t names = 0;
        std::vector<Elf64_Dyn> entries;
        for (uint64_t at = 0; at + sizeof(Elf64_Dyn) <= segment.p_filesz; at += sizeof(Elf64_Dyn)) {
            const auto entry = file.at<Elf64_Dyn>(segment.p_offset + at);
            if (entry.d_tag == DT_NULL)
                break;
            if (entry.d_tag == DT_STRTAB)
                names = offset_of(entry.d_un.d_ptr);
            entries.push_back(entry);
        }
        for (const Elf64_Dyn &entry : entries) {
            if (entry.d_tag == DT_NEEDED)
                elf.needed.push_back(file.text(names + entry.d_un.d_val));
            else if (entry.d_tag == DT_RPATH || entry.d_tag == DT_RUNPATH)
                elf.runpaths.push_back(file.text(names + entry.d_un.d_val));
        }
    }
    return elf;
}
