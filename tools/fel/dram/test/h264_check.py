"""Compare h264.c's parse of an Annex-B file with ffmpeg's trace_headers (python3 h264_check.py file.h264)."""
import re, subprocess, sys
src = sys.argv[1]
ours = subprocess.run(['./h264_host', src], capture_output=True, text=True).stdout.split('\n')
tr = subprocess.run(['ffmpeg', '-hide_banner', '-i', src, '-c', 'copy', '-bsf:v', 'trace_headers', '-f', 'null', '-'],
                    capture_output=True, text=True).stderr.split('\n')
# trace: blocks of "<offset> <name> <bits> = <value>"
blocks, cur = [], None
for l in tr:
    m = re.search(r'\] (Sequence Parameter Set|Picture Parameter Set|Slice Header)$', l)
    if m: cur = {'kind': m.group(1), 'f': {}, 'end': 0}; blocks.append(cur); continue
    m = re.search(r'\] (\d+)\s+(\S+)\s+([01]+) = (-?\d+)$', l)
    if m and cur is not None:
        off, name, bits, val = int(m.group(1)), m.group(2), m.group(3), int(m.group(4))
        if name == 'cabac_alignment_one_bit': cur.setdefault('align', off); continue
        cur['f'][name] = val; cur['end'] = off + len(bits)
ok = bad = 0
ol = [l for l in ours if l]
blocks = blocks[len(blocks) - len(ol):]   # ffmpeg also traces the extradata copy of SPS/PPS first
for blk, line in zip(blocks, ol):
    w = line.split(); kv = dict(zip(w[2::2], w[3::2])); f = blk['f']
    if blk['kind'] == 'Slice Header':
        checks = {'type': f['slice_type'] % 5, 'fn': f['frame_num'], 'qpd': f['slice_qp_delta'], 'bits': blk['end']}   # ours stops before the CABAC alignment 1-bits
        if 'num_ref_idx_l0_active_minus1' in f: checks['l0'] = f['num_ref_idx_l0_active_minus1']
    elif blk['kind'] == 'Sequence Parameter Set':
        checks = {'prof': f['profile_idc'], 'poc': f['pic_order_cnt_type'], 'refs': f['max_num_ref_frames'],
                  'w': f['pic_width_in_mbs_minus1'] + 1, 'h': f['pic_height_in_map_units_minus1'] + 1}
    else:
        checks = {'cabac': f['entropy_coding_mode_flag'], 'wp': f['weighted_pred_flag'], 'qp': 26 + f['pic_init_qp_minus26'],
                  't8': f.get('transform_8x8_mode_flag', 0)}
    errs = [f'{k} ours {kv.get(k)} ffmpeg {v}' for k, v in checks.items() if kv.get(k) != str(v)]
    if w[1] != '0': errs.append('parse error ' + w[1])
    if errs: bad += 1; print('MISMATCH', blk['kind'], errs)
    else: ok += 1
print(f'{src.split("/")[-1]}: {ok} headers match, {bad} mismatch, {len(blocks)} traced, {len(ol)} parsed')
