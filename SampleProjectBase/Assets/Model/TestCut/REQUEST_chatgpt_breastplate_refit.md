# 请求：重新给「铠甲稻草人」贴合胸甲（Breastplate）

## 背景
FORGE 的试斩里，最后一个稻草人穿着钢胸甲。游戏会**实时把模型切开**（用一个平面把网格切成两半，然后给切口封上盖子）。

现在的胸甲 `Assets/Model/TestCut/breastplate/Breastplate.obj` 是 2026-12-08 用 `breastplate/source/fit_breastplate.py` 贴上去的（Shrinkwrap + Solidify）。问题是**胸甲和稻草人的身体互相穿插**：
- 稻草人身体（Torso）有 **377 条边穿过钢板**。原因是低面数的钢板，面是平的，会像弦一样切进圆的身体；Shrinkwrap 只把钢板的**顶点**推到外面，面与面之间的部分还是会陷进去。
- 稻草人两侧的**横木手臂**（Torso 里 |x| > 0.28 m 的部分）**直接从胸甲两侧穿出来**，最深约 8 cm。

两个物体穿插的地方被切开时，两块切口会落在**同一个平面上**，就会出现 z-fighting（黑色的闪烁）。所以必须做到**完全不穿插**。

## 需要的输入
- 稻草人：`Assets/Model/TestCut/medieval-combat-dummy/Medieval_Combat_Dummy.obj`（物体 Post / Hips / Torso / Head，单位 m，高 1.8 m）。**不要改稻草人。**
- 原始铠甲：**"Low poly armor" by Rafilly**（https://rafilly.itch.io/low-poly-armor ，免费可用于游戏）。上次用的 `.blend` 没有留在项目里，请重新下载，或者用你那边还留着的文件。
- 上次的流程（可以直接改着用）：`breastplate/source/fit_breastplate.py`、`fit_params.json`、`bake_export_breastplate.py`。

## 要求（必须全部满足）
1. **完全不穿插**：稻草人的 Torso / Hips / Head 的任何边都不能穿过钢板，任何顶点都不能在钢板里面，并且**每个稻草人顶点离钢板表面至少 5 mm**。
   - 建议：Shrinkwrap 之前先**细分**（让面贴合曲面），或者加大 offset，或者两种都用。只推顶点是不够的。
2. **开手臂洞**：真正的胸甲在腋下是开口的。手臂（横木）所在的范围大约是：x = ±0.28 ~ ±0.46 m、高度 1.18 ~ 1.37 m（游戏坐标 y 向上；Blender 里是 z 向上）、前后 ±0.10 m。手臂洞的边缘要离手臂**至少 15 mm**。不要把整个肩甲都切掉；肩甲可以盖在手臂上方，但不能碰到手臂。
3. **每块钢板都是封闭的实体**（watertight/manifold）：0 条 non-manifold 边，没有自相交。如果有好几块（胸、肩甲……），**块与块之间也不能互相穿插**。
   - ⚠️ 上次我试过用 Blender 的 Boolean 挖洞，EXACT 会把网格弄坏、FLOAT 会留下几百条 non-manifold 边。请确认最后结果是封闭的。
4. **厚度**约 8 mm（和现在一样），面数 ≤ 6000 三角形（现在约 3200）。
5. **坐标、单位、朝向和现在的 `Breastplate.obj` 完全一样**（直接放在稻草人身上就对齐，游戏不做任何移动）。一个物体，名字叫 `Breastplate`。
6. 导出和上次一样：只有烘焙后的 UV、有法线、三角化、没有材质（参考 `bake_export_breastplate.py`）。贴图 `Breastplate_BaseColor.png` 用不重叠的 UV 烘焙。
7. **切口用的区域**：游戏把钢的切口贴到贴图里一块「大面积、纯钢色、没有花纹」的地方。现在是图片的 (0.24, 0.72)（左上角是原点，0~1）。请在新贴图里也留一块这样的区域（至少约 0.1 × 0.1），并**告诉我它的中心坐标**。

## 验收（请自己跑一遍，结果贴给我）
```
blender -b --disable-autoexec -P breastplate/source/validate_breastplate.py -- medieval-combat-dummy/Medieval_Combat_Dummy.obj breastplate/Breastplate.obj
```
最后一行要是 `RESULT: PASS`。现在的版本是：
```
dummy edges crossing steel: 377
dummy verts inside steel: 62
closest dummy vertex to steel: 0.0001 m (need >= 0.005)
RESULT: FAIL
```

## 交付物
- `breastplate/Breastplate.obj`、`breastplate/Breastplate_BaseColor.png`（覆盖旧的；旧的请先改名为 `_old` 备份）
- 修改后的脚本和参数（放在 `breastplate/source/`）
- 验收脚本的完整输出
- 正面、侧面、斜前方的预览图（稻草人 + 胸甲，能看到手臂洞）
- 切口用区域的中心坐标
