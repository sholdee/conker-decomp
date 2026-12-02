M2 round 3 work in progress (backup only, not for merge). Records: ~/conker-ws/permuter-results/.../notes*.md
"Round 3, M2" and ~/conker-ws/closeout/M2.tsv.
forms/fatalhit-41rows.c: blood.c with blood_spawnFatalHit's debug form (41 rows; s1/s2/s3 rotation).
forms/floor-1660.c: floor.c with collision_findFloorCore's best natural form (1724 asmdiff).
bin/: workspace scripts (paths point at ~/conker-ws/ws-co3-M2 and co3-M2-repo); compile.sh + jtcheck.py are the
FatalHit permuter guard (jump table and the bounds branch must match the ROM); qstart.sh starts a run from
permq.txt under perm.lock.
