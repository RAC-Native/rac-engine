# src/rac/io: files and bytes (stage A1, with platform; docs/DESIGN.md section 7). Header-only, namespace rac::io:
#   rac/io/mapped_file.h   MappedFile, a read-only mapping (platform::map_file); the same code in rac1, rac2 and rac3
#   rac/io/byte_reader.h   ByteReader, with rac1's wrap-safe bounds check (rac2 and rac3 had the older one and no user)
#   rac/io/iso9660.h       IsoImage, the disc image's files and SYSTEM.CNF (rac1's setup, rac2's and Deadlocked's readers in one)
rac_engine_add_module(io DEPS rac::platform)
