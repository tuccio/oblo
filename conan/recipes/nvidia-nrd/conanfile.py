from conan import ConanFile
from conan.tools.cmake import CMake, CMakeToolchain, cmake_layout
from conan.tools.files import copy, get
import os


class NrdConan(ConanFile):
    name = "nvidia-nrd"
    homepage = "https://github.com/NVIDIA-RTX/NRD"
    description = "NVIDIA Real-Time Denoisers (NRD) is a spatio-temporal API-agnostic denoising library."
    license = "MIT"

    package_type = "library"
    settings = "os", "arch", "compiler", "build_type"
    options = {
        "shared": [True, False],
        "fPIC": [True, False],
        "embeds_dxbc_shaders": [True, False],
        "embeds_dxil_shaders": [True, False],
        "embeds_spirv_shaders": [True, False],
    }
    default_options = {
        "shared": False,
        "fPIC": True,
        "embeds_dxbc_shaders": False,
        "embeds_dxil_shaders": False,
        "embeds_spirv_shaders": True,
    }

    short_paths = True

    def config_options(self):
        if self.settings.os == "Windows":
            del self.options.fPIC

    def configure(self):
        if self.options.shared:
            self.options.rm_safe("fPIC")

    def layout(self):
        cmake_layout(self, src_folder="src")

    def source(self):
        get(self, **self.conan_data["sources"][self.version], strip_root=True)

    def generate(self):
        tc = CMakeToolchain(self)
        tc.cache_variables["NRD_STATIC_LIBRARY"] = not self.options.shared
        tc.cache_variables["NRD_EMBEDS_DXBC_SHADERS"] = self.options.embeds_dxbc_shaders
        tc.cache_variables["NRD_EMBEDS_DXIL_SHADERS"] = self.options.embeds_dxil_shaders
        tc.cache_variables["NRD_EMBEDS_SPIRV_SHADERS"] = self.options.embeds_spirv_shaders
        tc.cache_variables["NRD_NRI"] = False
        if self.settings.compiler == "clang" and self.settings.arch == "x86_64":
            tc.extra_cxxflags.append("-msse4.1")
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build(target="NRD")

    def package(self):
        copy(self, "LICENSE.txt", self.source_folder, os.path.join(self.package_folder, "licenses"))
        copy(self, "*.h", os.path.join(self.source_folder, "Include"), os.path.join(self.package_folder, "include"))
        copy(self, "*.hpp", os.path.join(self.source_folder, "Include"), os.path.join(self.package_folder, "include"))
        copy(self, "NRD.hlsli", os.path.join(self.source_folder, "Shaders"), os.path.join(self.package_folder, "include"))
        copy(self, "NRDConfig.hlsli", os.path.join(self.source_folder, "Shaders"), os.path.join(self.package_folder, "include"))

        bin_dir = os.path.join(self.source_folder, "_Bin")
        copy(self, "*NRD*.lib", bin_dir, os.path.join(self.package_folder, "lib"), keep_path=False)
        copy(self, "*NRD*.a", bin_dir, os.path.join(self.package_folder, "lib"), keep_path=False)
        copy(self, "*NRD*.dll", bin_dir, os.path.join(self.package_folder, "bin"), keep_path=False)
        copy(self, "*NRD*.so*", bin_dir, os.path.join(self.package_folder, "lib"), keep_path=False)
        copy(self, "*NRD*.dylib", bin_dir, os.path.join(self.package_folder, "lib"), keep_path=False)

        if not self.options.shared:
            copy(self, "*ShaderMakeBlob*.lib", self.build_folder, os.path.join(self.package_folder, "lib"), keep_path=False)
            copy(self, "*ShaderMakeBlob*.a", self.build_folder, os.path.join(self.package_folder, "lib"), keep_path=False)

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "nrd")
        self.cpp_info.set_property("cmake_target_name", "nrd::nrd")
        if self.options.shared:
            self.cpp_info.libs = ["NRD"]
        else:
            self.cpp_info.libs = ["NRD", "ShaderMakeBlob"]
            self.cpp_info.defines.append("NRD_STATIC_LIBRARY")
