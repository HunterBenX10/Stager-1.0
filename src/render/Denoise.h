#pragma once
// Denoiser for the ray-traced image: Intel Open Image Denoise (the one Blender uses), loaded at run time from
// OpenImageDenoise.dll next to Stager.exe. It runs on the NVIDIA GPU (CUDA) when there is one, else the CPU,
// on a worker thread so the viewport never waits for it. Without the DLL Stager just shows the noisy image.
#include <string>
#include <vector>

namespace denoise {

enum DeviceChoice { Gpu = 0, Cpu = 1 };
enum Quality { Fast = 0, Balanced = 1, High = 2 };

bool available();                 // the DLL loaded
const std::string& loadError();   // why not, if not

// starts a job (copies the images in: RGB floats, w*h*3 each; albedo / normal may be empty). False while busy.
bool start(int w, int h, const std::vector<float>& color, const std::vector<float>& albedo, const std::vector<float>& normal,
           int device, int quality, int tag);
bool busy();
// the finished job's image (RGB floats), its size and tag, and the device that ran it; false if none is ready
bool fetch(std::vector<float>& out, int& w, int& h, int& tag, std::string& deviceName, std::string& error);

} // namespace denoise
