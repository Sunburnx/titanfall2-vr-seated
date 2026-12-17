# writes the weapon overrides of the helper: the visible gun keeps pointing where the shots go
import os, sys
quick = 'alternator_smg autopistol car esaw g2 hemlok hemlok_smg lmg lstar r97 rspn101 rspn101_og semipistol smart_pistol smart_pistol_og smr vinson'.split()
others = 'arc_launcher defender dmr doubletake epg mastiff mgl pulse_lmg rocket_launcher shotgun shotgun_pistol sniper softball wingman wingman_n'.split()  # their animation works a pump, bolt or hammer
keys = [f'viewkick_{a}_{b}' for a in ('pitch', 'yaw') for b in ('base', 'random')] + ['viewkick_roll_base', 'viewkick_roll_randomMin', 'viewkick_roll_randomMax',
        'viewkick_ads_weaponFraction_vmScale', 'viewkick_hipfire_weaponFraction_vmScale', 'viewmodel_shake_forward', 'viewmodel_shake_up', 'viewmodel_shake_right']
# and the game swings it when you fall, jump, crouch, turn or run along a wall
keys += [f'sway_{a}_{b}{z}' for a in ('min', 'max') for b in ('x', 'y', 'z', 'pitch', 'yaw', 'roll') for z in ('', '_zoomed')]
keys += [f'bob_{b}{z}' for b in ('vert_dist', 'horz_dist', 'pitch', 'yaw', 'roll') for z in ('', '_zoomed')]
keys += [f'sway_{m}_{c}{z}' for m in ['move_' + w for w in ('forward', 'back', 'left', 'right', 'up', 'down')] + ['turn_' + w for w in ('left', 'right', 'up', 'down')]
         for c in [f'translate_{b}' for b in 'xyz'] + [f'rotate_{b}' for b in ('pitch', 'yaw', 'roll')] for z in ('', '_zoomed')]
keys += [k + z for k in ('sway_translate_gain', 'sway_rotate_gain', 'bob_gain') for z in ('', '_zoomed')]
folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'companion', 'KBM.VR', 'keyvalues', 'scripts', 'weapons')
os.makedirs(folder, exist_ok=True)
for gun in quick + others:
    lines = [f'\t"{k}" "0"' for k in keys] + (['\t"fire_anim_rate" "20"'] if gun in quick else [])
    with open(os.path.join(folder, f'mp_weapon_{gun}.txt'), 'w', newline='\r\n') as f:
        f.write('WeaponData\n{\n' + '\n'.join(lines) + '\n}\n')
