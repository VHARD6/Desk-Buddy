import os
from PIL import Image, ImageDraw, ImageFont

# Canvas setup
W, H = 1400, 920
img = Image.new('RGB', (W, H), color='#121318')
draw = ImageDraw.Draw(img)

# Fonts
font_title = ImageFont.truetype(r'C:\Windows\Fonts\segoeuib.ttf', 32)
font_subtitle = ImageFont.truetype(r'C:\Windows\Fonts\segoeui.ttf', 18)
font_sec = ImageFont.truetype(r'C:\Windows\Fonts\segoeuib.ttf', 20)
font_pin = ImageFont.truetype(r'C:\Windows\Fonts\consola.ttf', 15)
font_label = ImageFont.truetype(r'C:\Windows\Fonts\segoeuib.ttf', 15)
font_small = ImageFont.truetype(r'C:\Windows\Fonts\segoeui.ttf', 13)
font_oled = ImageFont.truetype(r'C:\Windows\Fonts\consola.ttf', 14)

# Header
draw.text((50, 30), 'ESP32-C3 SuperMini + 1.3" OLED + Piezo Buzzer Wiring', fill='#ffffff', font=font_title)
draw.text((50, 72), 'Complete Benchtop Breadboard Connection Diagram (Push-Pull 6.6V Audio Drive)', fill='#94a3b8', font=font_subtitle)

# Helper for curved bezier wire
def draw_curved_wire(p1, p2, color, width=4, ctrl_offset=(0, 0)):
    cx1 = p1[0] + ctrl_offset[0]
    cy1 = p1[1] + ctrl_offset[1]
    cx2 = p2[0] - ctrl_offset[0]
    cy2 = p2[1] - ctrl_offset[1]
    points = []
    for t_i in range(101):
        t = t_i / 100.0
        x = (1-t)**3 * p1[0] + 3*(1-t)**2*t * cx1 + 3*(1-t)*t**2 * cx2 + t**3 * p2[0]
        y = (1-t)**3 * p1[1] + 3*(1-t)**2*t * cy1 + 3*(1-t)*t**2 * cy2 + t**3 * p2[1]
        points.append((x, y))
    for i in range(len(points)-1):
        draw.line([points[i], points[i+1]], fill=color, width=width)
    # End dots
    draw.ellipse((p1[0]-6, p1[1]-6, p1[0]+6, p1[1]+6), fill=color, outline='#ffffff', width=2)
    draw.ellipse((p2[0]-6, p2[1]-6, p2[0]+6, p2[1]+6), fill=color, outline='#ffffff', width=2)

# ==============================================================================
# 1. ESP32-C3 SuperMini (Center)
# ==============================================================================
esp_x, esp_y, esp_w, esp_h = 570, 160, 260, 420
# PCB outline
draw.rounded_rectangle((esp_x, esp_y, esp_x+esp_w, esp_y+esp_h), radius=12, fill='#1e222d', outline='#3b82f6', width=2)
# USB-C Connector at top
usb_w, usb_h = 70, 35
draw.rounded_rectangle((esp_x + (esp_w-usb_w)//2, esp_y - 12, esp_x + (esp_w+usb_w)//2, esp_y + 24), radius=6, fill='#94a3b8', outline='#cbd5e1', width=2)
draw.rounded_rectangle((esp_x + (esp_w-usb_w)//2 + 10, esp_y - 4, esp_x + (esp_w+usb_w)//2 - 10, esp_y + 14), radius=3, fill='#0f172a')
draw.text((esp_x + (esp_w)//2 - 20, esp_y + 30), 'USB-C', fill='#64748b', font=font_small)

# RF Shield / Chip
draw.rounded_rectangle((esp_x + 45, esp_y + 130, esp_x + esp_w - 45, esp_y + 300), radius=6, fill='#334155', outline='#64748b', width=2)
draw.text((esp_x + 75, esp_y + 195), 'ESP32-C3', fill='#f1f5f9', font=font_sec)
draw.text((esp_x + 80, esp_y + 225), 'SuperMini', fill='#94a3b8', font=font_subtitle)

# Antenna Trace at top left
draw.rectangle((esp_x + 20, esp_y + 15, esp_x + 45, esp_y + 65), fill='#854d0e', outline='#ca8a04')

# Left Pins (8 pins: 5, 6, 7, 8, 9, 10, 20, 21)
left_pins = [
    ('5', 'GPIO 5 (SCL)', True, '#10b981'),
    ('6', 'GPIO 6 (SDA)', True, '#f59e0b'),
    ('7', 'GPIO 7 (BUZZER A)', True, '#f97316'),
    ('8', 'GPIO 8 (BUZZER B)', True, '#a855f7'),
    ('9', 'GPIO 9', False, ''),
    ('10', 'GPIO 10', False, ''),
    ('20', 'GPIO 20', False, ''),
    ('21', 'GPIO 21', False, '')
]
esp_left_coords = {}
for i, (p_name, p_desc, is_used, p_color) in enumerate(left_pins):
    py = esp_y + 80 + i * 40
    px = esp_x + 18
    esp_left_coords[p_name] = (px, py)
    draw.ellipse((px-9, py-9, px+9, py+9), fill='#ca8a04', outline='#fef08a', width=1)
    draw.ellipse((px-5, py-5, px+5, py+5), fill='#0f172a')
    fill_col = p_color if is_used else '#94a3b8'
    draw.text((px + 16, py - 9), p_name, fill=fill_col, font=font_pin)

# Right Pins (8 pins: 5V, GND, 3V3, 4, 3, 2, 1, 0)
right_pins = [
    ('5V', '5V Power', False, ''),
    ('GND', 'GND', True, '#94a3b8'),
    ('3V3', '3.3V Power', True, '#ef4444'),
    ('4', 'GPIO 4', False, ''),
    ('3', 'GPIO 3', False, ''),
    ('2', 'GPIO 2', False, ''),
    ('1', 'GPIO 1', False, ''),
    ('0', 'GPIO 0', False, '')
]
esp_right_coords = {}
for i, (p_name, p_desc, is_used, p_color) in enumerate(right_pins):
    py = esp_y + 80 + i * 40
    px = esp_x + esp_w - 18
    esp_right_coords[p_name] = (px, py)
    draw.ellipse((px-9, py-9, px+9, py+9), fill='#ca8a04', outline='#fef08a', width=1)
    draw.ellipse((px-5, py-5, px+5, py+5), fill='#0f172a')
    fill_col = p_color if is_used else '#94a3b8'
    tw = draw.textlength(p_name, font=font_pin)
    draw.text((px - 16 - tw, py - 9), p_name, fill=fill_col, font=font_pin)

# ==============================================================================
# 2. 1.3" I2C OLED Display (Top-Right)
# ==============================================================================
oled_x, oled_y, oled_w, oled_h = 980, 160, 360, 250
draw.rounded_rectangle((oled_x, oled_y, oled_x+oled_w, oled_y+oled_h), radius=10, fill='#1e293b', outline='#0ea5e9', width=2)
draw.text((oled_x + 20, oled_y + 15), '1.3" I2C OLED Module', fill='#38bdf8', font=font_sec)

# OLED Screen Glass
glass_x, glass_y, glass_w, glass_h = oled_x + 30, oled_y + 55, 300, 140
draw.rounded_rectangle((glass_x, glass_y, glass_x+glass_w, glass_y+glass_h), radius=4, fill='#020617', outline='#334155', width=1)
draw.rectangle((glass_x+10, glass_y+10, glass_x+glass_w-10, glass_y+glass_h-10), outline='#1e293b')
draw.text((glass_x + 85, glass_y + 45), 'Clever Clever', fill='#ffffff', font=font_oled)
draw.text((glass_x + 105, glass_y + 70), 'Is Crazy', fill='#ffffff', font=font_oled)

# OLED 4 Header Pins at bottom
oled_pins = [
    ('GND', '#94a3b8'),
    ('VCC', '#ef4444'),
    ('SCL', '#10b981'),
    ('SDA', '#f59e0b')
]
oled_pin_coords = {}
pin_spacing = 60
start_px = oled_x + 90
for i, (p_name, p_col) in enumerate(oled_pins):
    px = start_px + i * pin_spacing
    py = oled_y + oled_h - 15
    oled_pin_coords[p_name] = (px, py)
    draw.ellipse((px-8, py-8, px+8, py+8), fill='#ca8a04', outline='#fef08a', width=1)
    draw.ellipse((px-4, py-4, px+4, py+4), fill='#0f172a')
    tw = draw.textlength(p_name, font=font_pin)
    draw.text((px - tw/2, py - 28), p_name, fill=p_col, font=font_pin)

# ==============================================================================
# 3. Piezo Buzzer (Bottom-Left)
# ==============================================================================
piezo_cx, piezo_cy = 250, 380
# Outer brass disc
draw.ellipse((piezo_cx - 100, piezo_cy - 100, piezo_cx + 100, piezo_cy + 100), fill='#d97706', outline='#b45309', width=3)
# Inner ceramic disc
draw.ellipse((piezo_cx - 70, piezo_cy - 70, piezo_cx + 70, piezo_cy + 70), fill='#e2e8f0', outline='#cbd5e1', width=2)
draw.text((piezo_cx - 50, piezo_cy - 20), 'PASSIVE PIEZO', fill='#475569', font=font_label)
draw.text((piezo_cx - 40, piezo_cy + 5), 'BUZZER DISC', fill='#64748b', font=font_small)

# Solder pads on buzzer
pad_a = (piezo_cx + 40, piezo_cy - 20)
pad_b = (piezo_cx + 50, piezo_cy + 30)
draw.ellipse((pad_a[0]-7, pad_a[1]-7, pad_a[0]+7, pad_a[1]+7), fill='#f97316', outline='#ffffff', width=2)
draw.ellipse((pad_b[0]-7, pad_b[1]-7, pad_b[0]+7, pad_b[1]+7), fill='#a855f7', outline='#ffffff', width=2)
draw.text((pad_a[0] - 110, pad_a[1] - 8), 'TERMINAL A (+)', fill='#f97316', font=font_small)
draw.text((pad_b[0] - 110, pad_b[1] - 8), 'TERMINAL B (-)', fill='#a855f7', font=font_small)

# Acoustic waves
for r_off in [115, 130, 145]:
    draw.arc((piezo_cx - r_off, piezo_cy - r_off, piezo_cx + r_off, piezo_cy + r_off), start=-60, end=60, fill='#f59e0b', width=2)

# ==============================================================================
# 4. DRAW WIRES
# ==============================================================================
# Wire 1: OLED VCC (Red) -> ESP32 3V3
draw_curved_wire(oled_pin_coords['VCC'], esp_right_coords['3V3'], '#ef4444', width=4, ctrl_offset=(30, 90))
# Wire 2: OLED GND (Grey/Black) -> ESP32 GND
draw_curved_wire(oled_pin_coords['GND'], esp_right_coords['GND'], '#94a3b8', width=4, ctrl_offset=(50, 110))

# Wire 3: OLED SCL (Green) -> ESP32 GPIO 5
draw_curved_wire(oled_pin_coords['SCL'], (esp_x + esp_w + 40, esp_y - 30), '#10b981', width=4, ctrl_offset=(0, -90))
draw_curved_wire((esp_x + esp_w + 40, esp_y - 30), esp_left_coords['5'], '#10b981', width=4, ctrl_offset=(-70, -20))

# Wire 4: OLED SDA (Yellow) -> ESP32 GPIO 6
draw_curved_wire(oled_pin_coords['SDA'], (esp_x + esp_w + 70, esp_y - 50), '#f59e0b', width=4, ctrl_offset=(0, -120))
draw_curved_wire((esp_x + esp_w + 70, esp_y - 50), esp_left_coords['6'], '#f59e0b', width=4, ctrl_offset=(-100, -30))

# Wire 5: Buzzer Terminal A (Orange) -> ESP32 GPIO 7
draw_curved_wire(pad_a, esp_left_coords['7'], '#f97316', width=4, ctrl_offset=(80, -20))

# Wire 6: Buzzer Terminal B (Purple) -> ESP32 GPIO 8
draw_curved_wire(pad_b, esp_left_coords['8'], '#a855f7', width=4, ctrl_offset=(80, 20))

# ==============================================================================
# 5. Summary Reference Legend Box (Bottom)
# ==============================================================================
legend_y = 640
draw.rounded_rectangle((50, legend_y, W - 50, legend_y + 240), radius=10, fill='#1e222d', outline='#334155', width=1)
draw.text((70, legend_y + 16), 'PIN CONNECTION QUICK REFERENCE SHEET', fill='#38bdf8', font=font_sec)

# Column 1: OLED
col1_x = 70
draw.text((col1_x, legend_y + 55), 'OLED DISPLAY (I2C):', fill='#ffffff', font=font_label)
oled_table = [
    ('VCC  -> ESP32  3V3  (Right Pin 3)', '#ef4444'),
    ('GND  -> ESP32  GND  (Right Pin 2)', '#94a3b8'),
    ('SCL  -> ESP32 GPIO 5 (Left Pin 1)', '#10b981'),
    ('SDA  -> ESP32 GPIO 6 (Left Pin 2)', '#f59e0b')
]
for idx, (t, c) in enumerate(oled_table):
    draw.rectangle((col1_x, legend_y + 88 + idx*28, col1_x + 12, legend_y + 100 + idx*28), fill=c)
    draw.text((col1_x + 22, legend_y + 85 + idx*28), t, fill='#cbd5e1', font=font_small)

# Column 2: Buzzer
col2_x = 520
draw.text((col2_x, legend_y + 55), 'PIEZO BUZZER (PUSH-PULL AUDIO):', fill='#ffffff', font=font_label)
buzzer_table = [
    ('Terminal A (Red Wire)   -> ESP32 GPIO 7 (Left Pin 3)', '#f97316'),
    ('Terminal B (Black Wire) -> ESP32 GPIO 8 (Left Pin 4)', '#a855f7'),
    ('* Push-pull driving gives 6.6V p-p (2x Loudness!)', '#38bdf8'),
    ('* Connect directly to pins — no resistor needed!', '#94a3b8')
]
for idx, (t, c) in enumerate(buzzer_table):
    if idx < 2:
        draw.rectangle((col2_x, legend_y + 88 + idx*28, col2_x + 12, legend_y + 100 + idx*28), fill=c)
        draw.text((col2_x + 22, legend_y + 85 + idx*28), t, fill='#cbd5e1', font=font_small)
    else:
        draw.text((col2_x + 5, legend_y + 85 + idx*28), t, fill=c, font=font_small)

# Column 3: Pro Tips
col3_x = 980
draw.text((col3_x, legend_y + 55), 'IMPORTANT TIPS & RULES:', fill='#f59e0b', font=font_label)
tips = [
    ('1. Unplug USB before moving wires on breadboard', '#e2e8f0'),
    ('2. Verify OLED printed pin order (GND-VCC vs VCC-GND)', '#e2e8f0'),
    ('3. Keep pins pressed firmly down if unsoldered', '#e2e8f0'),
    ('4. Hold disc by rim — do not squeeze ceramic face!', '#e2e8f0')
]
for idx, (t, c) in enumerate(tips):
    draw.text((col3_x, legend_y + 85 + idx*28), t, fill=c, font=font_small)

# Output Paths
out_artifact = r'C:\Users\omras\.gemini\antigravity\brain\55365bcd-b547-41ec-b4f6-77cfcc6436ba\piezo_oled_wiring_diagram.png'
out_local = r'C:\Games\esp32 keychain\piezo_oled_wiring_diagram.png'

img.save(out_artifact, quality=95)
img.save(out_local, quality=95)
print('Successfully generated wiring diagram!')
