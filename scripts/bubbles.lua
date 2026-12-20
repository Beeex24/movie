--@name 泡（スクリプトの例）
--@desc 下から上へのぼる泡。c:rand と c.time を使った例
--@track count,数,1,500,60
--@track size,大きさ,1,200,24
--@track speed,速さ,0,2000,160
--@color color,色,0xBFEFFF
--@int seed,乱数シード,0,9999,0

function draw(c)
  local p = c.p
  local w, h = c.width, c.height
  c:lineWidth(2)
  for i = 1, p.count do
    -- c:random(i, k) は i, k ごとに決まった 0〜1 の値（毎フレーム同じ）
    local x = (c:random(i + p.seed * 1000, 1) - 0.5) * w
    local r = p.size * (0.4 + c:random(i + p.seed * 1000, 2))
    local v = p.speed * (0.5 + c:random(i + p.seed * 1000, 3))
    local y = h / 2 + r - ((c:random(i + p.seed * 1000, 4) * (h + 2 * r) + v * c.time) % (h + 2 * r))
    x = x + math.sin(c.time * 2 + i) * r * 0.5
    c:color(p.color, 0.25)
    c:circle(x, y, r)
    c:color(p.color, 0.9)
    c:circle(x, y, r, false)
    c:color(0xFFFFFF, 0.8)
    c:circle(x - r * 0.35, y - r * 0.35, r * 0.18)
  end
end
