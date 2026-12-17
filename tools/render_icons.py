# Renders sourced Lucide SVG icons to PNGs for embedding.
# Requires: npx @resvg/resvg-js-cli (Node.js)
import os, subprocess, shutil

icons = ['settings','x','bluetooth','refresh-cw','power','volume-2','keyboard','chevron-down','check']
npx = shutil.which('npx') or 'npx'
os.makedirs('build/icons', exist_ok=True)
for name in icons:
    svg = open(f'resources/icons/{name}.svg', encoding='utf-8').read()
    svg2 = svg.replace('stroke="currentColor"', 'stroke="#FFFFFF"')
    tmp = f'build/icons/{name}.svg'
    open(tmp, 'w', encoding='utf-8').write(svg2)
    subprocess.check_call([npx,'--yes','@resvg/resvg-js-cli', tmp, f'resources/icons/{name}-64.png', '--fit-width','64','--fit-height','64'])
    print('ok', name)
