# 参考：Veach 的 MIS

Eric Veach 的多重重要性采样测试（论文，1997 年，图 9.2）。四块金属板从接近镜面（上）到有光泽（下），反射四个功率相同的发光球，半径从 3 厘米到 90 厘米，所以小球要亮得多。

- 只采样光源时，反射大光源的光滑板会有噪点。
- 只采样 BSDF 时，反射小光源的粗糙板会有噪点。
- 多重重要性采样能干净地渲染每个高光：哪一格有噪点，就说明权重有错。

各板的粗糙度为 GGX alpha 0.005、0.02、0.05 和 0.1，与 Mitsuba 的版本相同；光源的辐射亮度按 1 / r² 变化，最小的为 800。一盏昏暗的面光源照亮背景。

## 来源

[Veach 论文第 9 章](https://graphics.stanford.edu/papers/veach_thesis/)，[PBRT 13.4](https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/Path_Tracing)。
