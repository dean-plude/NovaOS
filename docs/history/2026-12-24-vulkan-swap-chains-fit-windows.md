## Direct3D 12 windows keep their picture the window's size

On Windows a Vulkan swap chain's images must match the size of its
window. When the window is resized, the GPU drivers tell the program so
on its next present, and it makes a new swap chain. Mesa's lavapipe,
which draws NovaOS's Vulkan on the CPU, never did. VKD3D-Proton, which
runs Direct3D 12 on it, waits to be told. So after GridCraft's window
was maximized, its new 1280x692 buffers were stretched into the old
1280x800 swap chain, and the bottom of the window was cut off. Its
picture was 1.16 times too tall, so a click on A1 selected A3.

Now NovaOS's Vulkan loader remembers each swap chain's window and size
for a CPU driver. A present to a window whose client area has changed
size returns `VK_SUBOPTIMAL_KHR`, as a GPU driver's would, so the
program makes a swap chain of the new size. GridCraft's test now clicks
A1 and types its sum there.
