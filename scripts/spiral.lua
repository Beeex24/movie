--@name 渦巻き（スクリプトの例）
--@desc Lua で書いたカスタムオブジェクトの例。scripts フォルダの .lua を書き換えると、次のフレームから反映されます
--@size 800,800
--@track arms,腕の数,1,24,5
--@track turns,巻き数,0.1,10,2.5,1
--@track speed,回転の速さ,-720,720,60,0
--@track width,太さ,0.5,60,6,1
--@color color,色,0x66CCFF
--@check glow,光らせる,1

-- draw(c) は毎フレーム呼ばれます。座標の原点は画像の中心、単位はプロジェクトのピクセル。
function draw(c)
  local p = c.p
  local radius = c.width / 2 - p.width
  c:color(p.color, 1)
  c:lineWidth(p.width)
  if p.glow then c:blend("add") end
  for arm = 0, p.arms - 1 do
    local pts = {}
    local steps = 120
    for i = 0, steps do
      local t = i / steps
      local a = (arm / p.arms + t * p.turns) * math.pi * 2 + math.rad(p.speed * c.time)
      pts[#pts + 1] = math.cos(a) * radius * t
      pts[#pts + 1] = math.sin(a) * radius * t
    end
    c:lines(pts)
    if p.glow then
      c:color(p.color, 0.5)
      c:glow(pts[#pts - 1], pts[#pts], p.width * 4)
      c:color(p.color, 1)
    end
  end
end
