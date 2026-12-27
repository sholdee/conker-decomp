# The oldest Linux systems that the release programs must run on (distributions from about 2022),
# as official container images pinned by digest. Sourced by record-abi.sh and loadcheck.sh.
declare -A TARGETS=(
    [ubuntu-22.04]=docker.io/library/ubuntu@sha256:9040fa528ca1bf83869d9572c53fa2047335e980ac5606774b369d3363d97591
    [debian-12]=docker.io/library/debian@sha256:33fc44453a598baa52b37ff6508fda79efcf6a2accca7c211eb59251ced5c300
)
