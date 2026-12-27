# 森林岛

一座 10 平方公里的岛：325 米高的山脊、6,750 棵树、一个湖、22 公里道路和四周的大海。*Tanegashima Highlands* 是同样的想法，面积是它的四倍。

按下 Play 开始飞行。一个单位是一米。

## 站点

### 草地边缘

草一直长到树下。草在 GPU 上生长，每平方米 48 根，并为花、灌木和岩石让出位置。

### 湖

平静的水面使下方的地面弯折，岸边有泡沫，湖底有光的花纹。

### 海岸公路

道路是贴合地面的网格，路肩上不长草。

### 群山

形状来自一张侵蚀出山脊和山谷的高度图。岩石、林地和草按高度和坡度混合。

### 森林上空

每棵冷杉的树干和针叶来自同一个模型。看起来越小，引擎绘制的模型越简单，最后换成图片。*Try it* 会显示用的是哪一种。

## 在编辑器中试一试

- 选中地形：地形面板中的 *Generate*、*雕刻*和*绘制*都作用于它，图层在检查器里。
- 高度图是 `Assets/Textures/Forest_Island_Eroded_Height.png`。灰度值就是高度：黑色为 -40 米，白色为 510 米。
- 选中一棵树，查看*细节层次 (LOD)* 中的*远处卡片*：在远处代替它的图片。这些图片在第一次打开场景时拍摄。
- 云、风、薄雾和两片水面都是独立的 Actor。

## 致谢

- 冷杉：LOLIPOP 的 [Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7)，[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)。
- 其他植物和岩石：`../Shared/Vegetation/Island/ATTRIBUTION.txt`。
- 地面：Rob Tuytel 的 [Forest Ground 01](https://polyhaven.com/a/forrest_ground_01)，Poly Haven，CC0。岩石：Rock063，[ambientCG](https://ambientcg.com/view?id=Rock063)，CC0。
- 高度图：`Assets/Textures/Forest_Island_Height.attribution.txt`。
- 参考了 Toni Macaroni 的[森林](https://youtu.be/uR5EvBWxN14)。
