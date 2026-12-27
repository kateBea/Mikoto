# 种子岛高地

一座 40 平方公里的岛：群山、27,000 棵树、一个湖、道路和四周的大海。Mikoto 渲染器的性能也是用它来测量的。

按下 Play 开始飞行。一个单位是一米。

## 站点

### 草地边缘

测量从这里开始。直到地平线的一切，不是真实的几何体，就是由几何体烘焙出的图片。

### 湖

平静的水面，岸边有泡沫。透过水看到的地面会发生弯折。

### 海岸公路

道路是铺在地面上的网格，路肩遮住了接缝。

### 群山

岛上最高的地方。它的形状来自一张 1,025 × 2,049 个点的高度图，上面侵蚀出了山脊和山谷。

### 森林上空

从这里看，大多数树只有几个像素高。它们是卡片：每张显示该树 256 张图片中最接近的三张。*Try it* 里还有其他降低开销的开关。

## 试一试

- **Virtual geometry** 用与屏幕尺寸相配的簇来绘制树干和岩石。
- **Level of detail** 是以像素为单位的误差：设为 4 能看出省掉了什么，设为 1 应该看不出来。
- 画面视图中的 **Triangles** 显示实际绘制的内容。

树的图片在编辑器第一次打开场景时拍摄。每种树需要一点时间，期间编辑器仍可使用。想要比较，请选中一棵树，在*细节层次 (LOD)* 下关闭*远处卡片*。

## 致谢

- 冷杉：LOLIPOP 的 [Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7)，[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)。
- 其他植物和岩石：`../Shared/Vegetation/Island/ATTRIBUTION.txt`。
- 地面：Rob Tuytel 的 [Forest Ground 01](https://polyhaven.com/a/forrest_ground_01)，Poly Haven，CC0。
- 高度图：`Assets/Textures/Tanegashima_Mountain_Height.attribution.txt`。山是虚构的，真实的岛更平坦。
- 参考了 Toni Macaroni 的[森林](https://youtu.be/uR5EvBWxN14)。
