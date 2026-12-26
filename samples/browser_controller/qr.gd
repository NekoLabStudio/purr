extends RefCounted

# A short printable URL in QR version 3-L, byte mode, mask 0.
# One 55-byte data block, 15 check bytes and a four-module quiet zone.
const SIDE := 29
const QUIET := 4

static func _multiply(a: int, b: int) -> int:
	var result := 0
	while b:
		if b & 1:
			result ^= a
		b >>= 1
		a <<= 1
		if a >= 256:
			a ^= 0x11d
	return result

static func _codewords(data: PackedByteArray) -> PackedByteArray:
	var bytes := PackedByteArray([0x40 | (data.size() >> 4)])
	var last := data.size() & 15
	for byte in data:
		bytes.append((last << 4) | (byte >> 4))
		last = byte & 15
	bytes.append(last << 4)
	var pad := 0xec
	while bytes.size() < 55:
		bytes.append(pad)
		pad ^= 0xfd
	var divisor := PackedByteArray([1])
	var root := 1
	for i in 15:
		divisor.append(0)
		for j in range(divisor.size()-1, 0, -1):
			divisor[j] ^= _multiply(divisor[j-1], root)
		root = _multiply(root, 2)
	var work := bytes.duplicate()
	for i in 15:
		work.append(0)
	for i in 55:
		var factor := work[i]
		for j in 16:
			work[i+j] ^= _multiply(factor, divisor[j])
	bytes.append_array(work.slice(55))
	return bytes

static func encode(url: String) -> Image:
	var data := url.to_utf8_buffer()
	if data.is_empty() or data.size() > 53:
		return null
	var bytes := _codewords(data)
	var fixed := {}
	for i in SIDE:
		fixed[Vector2i(6,i)] = i % 2 == 0
		fixed[Vector2i(i,6)] = i % 2 == 0
	for centre: Vector2i in [Vector2i(3,3), Vector2i(25,3), Vector2i(3,25), Vector2i(22,22)]:
		var alignment := centre.x == 22
		var radius := 2 if alignment else 4
		for y in range(-radius, radius+1):
			for x in range(-radius, radius+1):
				var d := maxi(absi(x), absi(y))
				fixed[centre + Vector2i(x,y)] = d != 1 if alignment else d != 2 and d != 4
	for i in 15:
		var bit := (0x77c4 & (1 << i)) != 0
		var p := i if i < 6 else i+1
		fixed[Vector2i(8,p) if i < 8 else Vector2i(7 if i == 8 else 14-i,8)] = bit
		fixed[Vector2i(28-i,8) if i < 8 else Vector2i(8,14+i)] = bit
	fixed[Vector2i(8,21)] = true
	var index := 0
	var right := SIDE-1
	var up := true
	while right > 0:
		if right == 6:
			right -= 1
		for i in SIDE:
			for x in [right, right-1]:
				var y: int = SIDE-1-i if up else i
				var point := Vector2i(x,y)
				if fixed.has(point):
					continue
				var dark := index < 560 and (bytes[index >> 3] & (128 >> (index % 8))) != 0
				fixed[point] = dark != ((x+y) % 2 == 0)
				index += 1
		right -= 2
		up = not up
	var image := Image.create_empty(SIDE+2*QUIET, SIDE+2*QUIET, false, Image.FORMAT_L8)
	image.fill(Color.WHITE)
	for point in fixed:
		if fixed[point]:
			image.set_pixel(point.x+QUIET, point.y+QUIET, Color.BLACK)
	return image
