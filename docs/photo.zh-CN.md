# 在 Mac 上使用浮点摄影配方

[English](photo.md) · [示例配方](../examples/mac) · [参数参考](../Agent/schema.json)

这一版需要 Apple 芯片的 Mac 和 macOS 26 或以上系统。请用当前开发分支构建。已发布的 2.0 Beta 1 还没有这条处理路径。可以先运行 `capabilities`，确认返回的 `photo` 对象里有需要的滤镜。Mac 和 Windows 原来的图层工作流都保留了。

## 先跑一张日落

在装有 macOS SDK 和 Swift 工具链的 Mac 上，进入仓库根目录。每次运行都换一个新的输出目录。

```sh
bash Agent/build.sh
C="$PWD/Agent/cli.py"
"$C" doctor
"$C" capabilities
"$C" run examples/mac/studio.json sunset
```

打开 `sunset/preview.png` 看画面，`selection-0.png` 看水面反光选区，`scope-waveform.png` 看明暗分布。试着在 `sunset/recipe.json` 里调整 `light` 的曝光，再换个目录渲染。这份配方从空白画布开始，开箱就能跑。

| 配方 | 需要准备 | 适合试什么 |
| --- | --- | --- |
| [studio](../examples/mac/studio.json) | 无 | 对照 Display P3 16 位 PNG、sRGB 软打样和浮点 EXR。把 `photo.outputNode` 设为 `sun`，查看胶片和色调映射前的高光。 |
| [negative](../examples/mac/negative.json) | 把 `original.NEF` 换成支持的 RAW | 查看暗部蒙版。把 `photo.version` 从 0 切到 1，比较色温滑块带来的变化。 |
| [retouch](../examples/mac/retouch.json) | 一张人像，并按原图调整示例坐标 | 分离再重组高低频，在独立透明层上修补，最后画中性灰加深减淡图。 |
| [series](../examples/mac/series.json) | 1 至 16 张参考图，以及要统一风格的组照 | 先看对比图，再根据偏差清单单独微调各自的 `matched.json`。 |
| [bracket](../examples/mac/bracket.json) | 正常、欠曝和过曝三张照片 | 填入实际 EV 差，检查对齐报告和合并后的场景线性 EXR。 |

## 从一张 NEF 开始

可以把配方复制到照片旁边。JSON 里的相对路径以配方文件所在目录为准。以下命令假设当前目录里有 `negative.json` 和 `original.NEF`。

```sh
"$C" inspect original.NEF
"$C" proxy negative.json draft
"$C" run draft/recipe.json full
```

`proxy` 适合在原始画幅上试调 RAW，草稿会缩小，配方仍然保留原图坐标。普通图片、改变尺寸和多张合成用 `preview`，它按全尺寸计算，省略正式导出。定稿时请看全尺寸局部、蒙版和 `report.json`。保留原片、所有引用文件和 `recipe.json`。自动保存的配方里有本机绝对路径。

**画质和输出。** 在配方顶层加入 `"photo":{}` 即可启用浮点引擎。工作空间是扩展线性 Display P3，RGBA 各 32 位浮点，使用预乘 Alpha。macOS 读取输入文件的 ICC，无配置文件时由系统解码器解释颜色。RAW 默认关闭色域映射、增益增强和支持关闭的局部色调映射。相机支持和高光表现仍受文件与系统版本影响。浮点模式有自己的一套 `camera` 参数，迁移图层配方前先看 `schema.photo` 和 `schema.mac.photo`。

- `photo.output` 可选 `sRGB`、`displayP3`、`adobeRGB` 和 `proPhoto`，也可以改用 `outputICC:{"path":"target.icc"}` 指定本地 RGB 配置文件。`proof` 或 `proofICC` 生成转换后的 sRGB 模拟图。使用自定义 ICC 时，色域警告会检查实际 16 位转换后再转回工作空间的色差。配置文件变换本身有损时也可能触发提醒。
- 默认输出 `png16`。PNG、TIFF、JPEG、预览和 `comp` 快照的显示范围有限，需要时在末尾加 `toneMap`。想保留 HDR，另存一份色调映射前的 `exr`。EXR 始终使用线性 Display P3、32 位浮点、色度坐标和预乘 Alpha，可保留负值和超过白点的亮度。它保存场景亮度，不带 PQ、HLG 或增益图。
- 浮点模式的 `comp` 是单层 16 位 sRGB 快照，方便用 v14 格式交换。继续编辑请用 JSON 节点。需要传统可编辑图层或 PDF 时，省略 `photo`。

**RAW 降噪。** 按需添加 `raw.aiDenoise`。它利用同一张照片训练一个小型盲点预测网络。`asShot.aiDenoise` 会报告处理域、噪声估计值，以及网络在留出的样本上能否胜过邻域均值。请放大检查细节。`color`、`banding`、`moire` 和迭代锐化 `sharpen` 可以分别调整。`superResolution` 用边缘导向插值放大两倍，尽量保留原有纹理。

| 处理域 | 实际路径 |
| --- | --- |
| `auto` | 兼容的非压缩 16 位条带式 Bayer DNG 先按同色像素降噪。其他文件，包括直接打开的 NEF，走 Apple RAW 解码后的线性 RGB 降噪。 |
| `linear` | Apple RAW 解码后的线性 RGB 降噪。普通图片也可通过 `aiDenoise` 节点调用。 |
| `bayer` | 强制使用支持的传感器 DNG。对内存副本降噪后，由 Apple 去马赛克。 |
| `joint` | 用原生算法联合降噪和去马赛克。需要包含色彩矩阵和拍摄白平衡、未裁切的完整 Bayer DNG。只接受 `raw.wbGains`、`profileKelvin` 和 `exposure` 等专用控制。草稿也会先处理整块传感器数据。 |

如果 LibRaw 能解开手头的压缩 Bayer 文件，可选用 `uv run --script Agent/Tools/bayer_dng.py original.NEF sensor.dng` 生成一份新的传感器 DNG。这个辅助工具单独安装依赖，会省略厂商私有元数据、镜头信息和机内校正。请保留原始 NEF，并对照检查。具体机型和压缩方式，特别是尼康高效率和高效率★，要以解码器实际支持情况为准。

**相机与镜头。** `lensProfile` 从 EXIF 读取信息，也可手动指定 `lens`、`focal` 和 `aperture`，对照[尼康 Z 镜头数据](../Agent/Profiles/NikonZ.json)。从 `nodes[].profile` 查看实际生效的校正。若系统支持，叠加镜头配置前先关闭 Apple 镜头校正，避免重复处理。`calibrate` 可以从采样点或平整的 6×4 Classic 色卡拟合可复用的矩阵。深肤色色块朝左上，按顺时针标注四个外角，引擎会按透视定位采样点。`nodes[].profile.fitDeltaE00` 列出每个拟合色块校准前后的 D50 CIEDE2000 色差。想看矩阵用在别的照片上表现如何，可以另拍一张色卡验证。`cameraProfile` 可接收线性 P3 矩阵，或应用相对 DCP 变换。非 DNG 原片需要提供匹配的 XYZ 到相机空间的 `baseMatrix` 或 `baseProfile`。支持单、双光源、前向矩阵、色相饱和度映射、风格表、曝光偏移和色调曲线。`matrixOnly` 只取 ColorMatrix。相对变换的结果会与厂商原生显影有所不同。

## 用节点和蒙版修改局部

每个节点默认接上一个输出，也可以用 `inputNode` 指向 `source` 或前面某个 `id`。`mix` 用 `with` 接入另一路。`enabled:false` 可让滤镜暂时旁路。`smartObject` 能对当前画面或 `path` 链接的图片应用一串滤镜。混合和蒙版要求两路尺寸一致。`photo.version` 决定采用 `photo.history` 的前几次修改。比如想把原始白平衡改到 4900 K，在数组里追加下方记录，再切到新版本。

```json
{"node":"source","changes":{"raw":{"temperature":4900}}}
```

默认关闭缓存。若显影耗时，可在 `photo` 里加入 `"cacheMB":800,"cacheNodes":["source"]`，下次运行再加 `"cacheFrom":{"path":"previous/photo.cache"}`。一帧 4500 万像素的浮点图像约占 687 MiB。相关输入变化后，依赖它的缓存自动失效。导出蒙版图片时会重新计算滤镜节点。缓存里有全尺寸图像，请只用自己可信的本地文件。

`lights`、`darks` 和 `midtones` 各有 1 至 5 级。它们可以和亮度范围、饱和度范围、渐变及已有选区求交集、并集或相减。`blendIf` 用四个有序端点控制渐入、全强度和渐出区间。范围选区使用显示编码后的 P3 数值。下面的节点会保护嘴唇和眼睛，并检查提亮区域有没有超出面部皮肤。

```json
{"id":"cheeks","op":"exposure","exposure":0.18,
 "mask":{"kind":"combine","mode":"subtract","masks":[
   {"kind":"portrait","part":"faceSkin","index":0,"expected":1},
   {"kind":"portrait","part":"eyes","index":0},
   {"kind":"portrait","part":"lips","index":0}]},
 "maskCheck":{"within":{"kind":"portrait","part":"faceSkin","index":0},"maxOutside":0.01}}
```

在顶层加 `"masks":["cheeks"]` 导出选区。`index:0` 表示检测到的最左边一张脸。Vision 关键点、颜色估计和边缘细化遇到遮挡、逆光发丝或五官细节时可能出错，记得放大看蒙版。`extract` 可用前景蒙版抠图，`decontaminate` 减轻边缘染色。

头发、皮肤、衣物等类别也可使用本地 [MediaPipe 模型](../THIRD_PARTY_NOTICES.md)。渲染器不会自动下载。选择启用时，运行 `python3 Agent/Tools/portrait_model.py portrait.tflite`，蒙版写成 `{"kind":"portrait","part":"hair","model":{"path":"portrait.tflite"}}`。模型是独立文件，约 16.4 MB。

## 调色、组照和检查成片

- `colorCurves` 支持六种色相、饱和度、亮度关系曲线。`channelMixer`、`selectiveColor`、`colorWarper`、`logWheels` 和 `lut3D` 都能配合选区使用。把 `photo.lutSize` 设为 33，可把全局 Display P3 调色导出为 `grade.cube`。LUT 无法记录 RAW 解码、局部蒙版和空间滤镜。如需包含 `film`，先将颗粒、红晕和泛光设为零。固定随机种子可以复现同样的颗粒。
- 运行 `"$C" batch series.json set a.jpg b.jpg`。`match` 用参考图统计量的中位数为每张图生成可编辑步骤。`recipe.json` 会重新分析参考图，`matched.json` 固定本张照片的匹配结果。`consistency.json` 标出需要复查的照片，`index.json` 对应编号目录，20 张以内还有 `compare.png`。暖色和肤色判断是近似的，指定人物可用审核过的 `skinMask`。
- `hdrMerge`、`focusStack` 和 `panorama` 在当前画面上增加 1 至 32 帧。HDR 的 +1 EV 表示亮度是基准帧的两倍，省略时从重叠区估计。全景按拍摄顺序排列。查看 `nodes[].stack.frames`，放大检查接缝。重复纹理、运动和视差可能导致误配，可逐帧指定 `offset` 或 `transform`。
- `quality.flags` 提醒你复查剪切、色阶断裂、光晕、纹理损失及可疑肤色变化。示波器使用预览尺寸采样，直方图有 4096 档，蒙版检查使用当前处理分辨率。`outputChecks` 会检查 PNG、TIFF 和 JPEG 实际写入的位深与颜色配置。
