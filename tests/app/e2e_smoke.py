from e2e_lib import *

with Env() as e:
    page = e.open(wait_ok=False)
    page.wait_for_timeout(600)
    e.shot('00_boot')
    page.wait_for_selector('#app[data-conn=ok]', timeout=15000)
    page.wait_for_timeout(2500)
    e.shot('01_portrait')
    check('page connected', page.get_attribute('#app', 'data-conn') == 'ok')
    check('no JS errors', not e.errors, e.errors)
    print('console:', [c for c in e.console if c[0] in ('error', 'warning')][:10])
    print('DIST', page.inner_text('#tDist'), '|', page.inner_text('#tZone'), '| BATT', page.inner_text('#tBatt'), '| MODE', page.inner_text('#tMode'))
    page.set_viewport_size({'width': 844, 'height': 390})
    page.wait_for_timeout(800)
    e.shot('02_landscape')
    print(e.rig.state())
sys.exit(summary())
