# The program icon

This icon shows an upright gold S and the handwritten red 64 of the Sloprano 64 logo. The maintainer of the project
designed it and made the picture with the image generation of ChatGPT. It is not game data. `Sloprano64-master.png` holds
a Content Credentials record (C2PA) that names ChatGPT and says that a trained model made the picture. The record stays
in the file. The other files hold no such record.

Never change, convert or optimize these files: the checks compare their bytes. A new icon comes from the project as
a complete new set.

| File | Use |
| --- | --- |
| `Sloprano64.ico` | Windows: the icon resource of each program that a player sees (the single .exe, sloprano64.exe, conker-play.exe, presenter.exe). Linux: the build compiles its bytes into each program that opens a window, which sets the 128 x 128 image as the window icon (port/front/window_icon.h). Ten 32-bit images with transparency at 16, 20, 24, 32, 40, 48, 64, 96, 128 and 256 pixels. |
| `png/sloprano64-N.png` | Transparent PNG images of N x N pixels, for the Linux AppImage (`.DirIcon`, the `.desktop` icon and the hicolor sizes). Each size of the .ico equals its PNG pixel for pixel (port/tests/test_single_exe.py). |
| `Sloprano64.icns` | Kept for the later macOS work. Nothing uses it yet. |
| `Sloprano64-master.png` | The original transparent picture, 1254 x 1254 pixels, with its C2PA record. |

port/tools/gamedatacheck.py pins each file by its path and SHA-256 (OWNER_ART). A pinned file skips the tests for file
types, binary files and size. Its bytes still go through the search for copies of the ROM. Any other bytes at these
paths fail the check.

## SHA-256

```
f86012e7ee7d233ba939cc050ce0158b84657f4a19cb0c73efbf34b04f1368bc  Sloprano64.ico
bfe4281d12bfa85f7a773031c79e61c7aee93573be85b3742fe135ffe5f3ec67  Sloprano64.icns
8b1ab225b5e5eace511c141f0f72e244093c5aa362b33d8adf16ca86b3a45126  Sloprano64-master.png
83057ecc4e19738efea5082bda23ab05f561fe0f4a324f52941f85c2b97dc9da  png/sloprano64-16.png
6ad1544099d4deb1e1d10ad847e2f427a73295adbfce0f884750a2a234318109  png/sloprano64-20.png
30f30226153d9d80497d1ae33e84963be99a3d3b759b8cd060c93111d6f88776  png/sloprano64-24.png
93e3ed590b72d6a88df3d87d459840df023b5a2a712f9ced10121498f39989ae  png/sloprano64-32.png
75285e52788cfc943a0344db144befea682f06a454465154a0adb5df987f0081  png/sloprano64-40.png
f692ba020dfff2330b49fe09658d855da49cf86f0512dff736e7f15491cceed2  png/sloprano64-48.png
01c6fda90373a9affbfec2432b5da589391be315d9d27d18b4dd94326205f53a  png/sloprano64-64.png
9fa48a138b7535ffd774a08b7274200ad3ef40179378bdaa1da259e513ec5787  png/sloprano64-96.png
84544c69c042da293daaf658190daa8e5576eb9ad8627f008692fecc4c352ea2  png/sloprano64-128.png
bb105088f95cbcf4cea6c0f560d4677d7f969722f2acac68b25e99f79319b4ec  png/sloprano64-256.png
01f9eb372529ed381d7d4262f7d6b6e32e34efc53e6363c5be160c04c1de0753  png/sloprano64-512.png
9879f1151bc9dd8ea42a69b3e69ecc459507f5bd2cb3a96d52354caf0d6f7fc5  png/sloprano64-1024.png
```

Check them with `cd port/package/icon && sed -n '/^```$/,/^```$/p' README.md | grep -v '^```' | sha256sum -c`.
