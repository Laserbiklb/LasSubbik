# запуск с замером видеопамяти: card.sh <куда> <что…>
O=$1; shift; nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits -lms 250 > $O.mem & P=$!
timeout 100 "$@" > $O; echo "код $?"; kill $P; echo "видеопамять: было $(head -1 $O.mem), больше всего $(sort -n $O.mem | tail -1) МБ"
