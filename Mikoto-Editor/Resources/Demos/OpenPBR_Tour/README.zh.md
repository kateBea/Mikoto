# OpenPBR 导览

OpenPBR Surface 是 Mikoto 唯一的材质模型，这里每个参数占一行。一行从左到右扫过它的参数，其余都保持规范的默认值，所以每行只展示那一个控件的作用。

按下 Play，沿着四块面板飞行。

## 站点

### 基底与镜面

Base_metalness（铜）、specular_roughness、base_diffuse_roughness（EON）、黑色基底上的 specular_ior、specular_weight、金属上的 specular_color（OpenPBR 的 F82 边缘染色）。

### 各向异性与涂层

Specular_roughness_anisotropy、coat_weight、金属上的 coat_roughness、coat_color、coat_darkening、coat_ior。

### 绒毛、透射及其他

Fuzz_weight、fuzz_roughness、transmission_weight、transmission_depth、subsurface_weight、thin_film_thickness。

### 自发光与色散

以尼特为单位的 Emission_luminance（10,000 尼特相当于 1），以及只有在光谱路径追踪下才看得到的 dispersion_scale。

## 用来做什么

用它来比较渲染器：光栅化用同样的能量表近似路径追踪器的 BSDF，所以各行在两者中应当看起来一样。Rendering > Reference Renders 可以保存基准图像，并用 FLIP 测量差异。

每个材质都是普通的 OpenPBR 材质：在材质编辑器中打开一个，就能看到它扫过的参数。

## 来源

[OpenPBR Surface 规范](https://academysoftwarefoundation.github.io/OpenPBR/)，[Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf)。
