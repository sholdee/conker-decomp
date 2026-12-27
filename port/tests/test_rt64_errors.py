"""plume prints most errors of Vulkan and goes on. port/rt64/plume-stencil.patch adds a check after these prints.
No ROM and no GPU.

A lost device ends the game, and so does exhausted memory, except for the swap chain, which RT64 makes again at the
next picture. A shader or a pipeline that the driver refuses ends the game too. The probe in port/rt64/conker/test/error_cases.h plants each result. This test compares the list of all
prints in the patched plume_vulkan.cpp with the list below, so that a new version of plume cannot add an unknown one.
That part needs the source tree of port/rt64/build.sh. Without the tree, only the patch is tested."""
from collections import Counter
from pathlib import Path
import re
import subprocess
import unittest

RT64 = Path(__file__).resolve().parents[1] / "rt64"
PATCH = RT64 / "plume-stencil.patch"
# A lost device or exhausted memory ends the game.
FATAL = Counter("""
    vkBeginCommandBuffer vkEndCommandBuffer vkQueueSubmit vkWaitForFences
    vmaCreateBuffer vmaMapMemory vkCreateBufferView vmaCreateImage vkCreateImageView vkCreateImageView
    vmaFindMemoryTypeIndex vmaCreatePool
    vkCreateDescriptorSetLayout vkCreatePipelineLayout vkCreateShaderModule vkCreateSampler vkCreateComputePipelines
    vkCreateGraphicsPipelines vkCreateRenderPass vkCreateRenderPass vkAllocateDescriptorSets vkCreateDescriptorPool
    vkCreateFramebuffer vkCreateQueryPool vkCreateCommandPool vkAllocateCommandBuffers vkCreateFence vkCreateSemaphore
    """.split())
# Only a lost device ends the game. plume prints nothing for the last two.
LOST = Counter("vkCreateSwapchainKHR vkGetSwapchainImagesKHR vkAcquireNextImageKHR vkQueuePresentKHR".split())
SILENT = {"vkAcquireNextImageKHR", "vkQueuePresentKHR"}
# Prints with no check: statistics and names, ray tracing (not used), and the start of Vulkan, which has its own report.
UNCHECKED = Counter("""
    vkSetDebugUtilsObjectNameEXT vkGetRefreshCycleDurationGOOGLE vkGetQueryPoolResults
    vkCreateAccelerationStructureKHR vkCreateRayTracingPipelinesKHR vkGetRayTracingShaderGroupHandlesKHR
    vkCreateWin32SurfaceKHR vkCreateAndroidSurfaceKHR vkCreateXlibSurfaceKHR vkCreateMetalSurfaceEXT
    SDL_Vulkan_CreateSurface vkGetPhysicalDeviceSurfaceSupportKHR vkCreateDevice vmaCreateAllocator volkInitialize
    vkCreateInstance""".split())
OTHER = Counter("""Image count differs from the texture count.
Command queue does not support present.
No known supported alpha compositing mode
No compatible surface formats were found.
No supported alpha compositing mode was found.
Unable to find devices that support Vulkan.
Unable to find a device with the required features.
Missing required extension: %s.
Missing required extension: %s.
Vulkan device: %s, driver version 0x%X, Vulkan %u.%u.%u.
Unable to create device. Required extensions are missing.
Unable to create instance. Required extensions are missing.""".splitlines())
CHECK = re.compile(r'throwIf(Lost|Fatal)\(res, "(\w+)"\);')


def checks(lines):
    """Count the checks by kind and call."""
    found = {"Lost": Counter(), "Fatal": Counter()}
    for line in lines:
        if match := CHECK.search(line):
            found[match[1]][match[2]] += 1
    return found


def prints(source):
    """Count the prints to the terminal: with a check right after them, without one, and those that name no call."""
    lines = source.splitlines()
    checked, unchecked, other = Counter(), Counter(), Counter()
    for number, line in enumerate(lines):
        if "fprintf(stderr" not in line:
            continue
        if not (match := re.search(r'fprintf\(stderr, "(.+?)(?:\\n)?"', line)):
            raise ValueError(f"unreadable print in line {number + 1}: {line.strip()}")
        failed = re.match(r"(\w+) failed with ", match[1])
        if not failed:
            other[match[1]] += 1
        elif (check := CHECK.search(lines[number + 1])) and check[2] == failed[1]:
            checked[failed[1]] += 1
        else:
            unchecked[failed[1]] += 1
    return checked, unchecked, other


class PlumeErrors(unittest.TestCase):
    def test_patch(self):
        patch = PATCH.read_text()
        found = checks(line for line in patch.splitlines() if line.startswith("+"))
        self.assertEqual(found["Fatal"], FATAL)
        self.assertEqual(found["Lost"], LOST)

    def test_every_print_is_known(self):
        pin = re.search(r"^pin=(\w+)$", (RT64 / "build.sh").read_text(), re.M)[1]
        key = subprocess.run([RT64 / "patches.sh", "key"], check=True, capture_output=True, text=True).stdout.strip()
        tree = RT64.parent / "build/rt64" / f"{pin}-{key}"
        if not (tree / "prepared").exists():
            self.skipTest("no source tree for this patch. Run port/rt64/build.sh")
        source = (tree / "src/src/contrib/plume/plume_vulkan.cpp").read_text()
        checked, unchecked, other = prints(source)
        self.assertEqual(checked, FATAL + Counter({call: LOST[call] for call in LOST if call not in SILENT}))
        self.assertEqual(unchecked, UNCHECKED)
        self.assertEqual(other, OTHER)
        self.assertEqual(checks(source.splitlines()), {"Lost": LOST, "Fatal": FATAL})

    def test_prints_are_read(self):
        one = '    fprintf(stderr, "vkNew failed with error code 0x%X.\\n", res);\n    return;\n'
        self.assertEqual(prints(one)[1], Counter(["vkNew"]))
        wrong = one.replace("return;", 'throwIfFatal(res, "vkOld");')
        self.assertEqual(prints(wrong)[1], Counter(["vkNew"]))
        with self.assertRaisesRegex(ValueError, "unreadable"):
            prints("    fprintf(stderr, text);\n")


if __name__ == "__main__":
    unittest.main()
