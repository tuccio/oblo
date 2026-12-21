import os
from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.files import copy, get


class SlangConan(ConanFile):
    name = "slang"
    homepage = "https://github.com/shader-slang/slang"
    description = "Slang shading language compiler and reflection library."
    license = "Apache-2.0"

    package_type = "shared-library"
    settings = "os", "arch"

    short_paths = True

    def validate(self):
        os_name = str(self.settings.os)
        arch = str(self.settings.arch)
        if os_name not in self.conan_data["sources"] or arch not in self.conan_data["sources"][os_name]:
            raise ConanInvalidConfiguration(f"Unsupported platform for prebuilt slang: {os_name}/{arch}")

    def build(self):
        get(self, **self.conan_data["sources"][str(self.settings.os)][str(self.settings.arch)][self.version])

    def package(self):
        copy(self, "*", os.path.join(self.build_folder, "include"), os.path.join(self.package_folder, "include"))
        copy(self, "*", os.path.join(self.build_folder, "lib"), os.path.join(self.package_folder, "lib"))
        copy(self, "*", os.path.join(self.build_folder, "bin"), os.path.join(self.package_folder, "bin"))
        copy(self, "LICENSE*", self.build_folder, os.path.join(self.package_folder, "licenses"))

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "slang")
        self.cpp_info.set_property("cmake_target_name", "slang::slang")
        self.cpp_info.includedirs = ["include"]
        self.cpp_info.libdirs = ["lib"]
        self.cpp_info.bindirs = ["bin"]
        self.cpp_info.libs = ["slang"]
