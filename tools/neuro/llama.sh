# llama.sh <vulkan|cpu> <wav> — распознать через llama.cpp с замером видеопамяти
N=${LASSUBBIK_NEURO:-D:/ByLaserbik/LasSubbik2-tools/neuro}; [ "$1" = cpu ] && D="--device none -ngl 0 --no-mmproj-offload" || D="--device Vulkan0 -ngl all"
s=$(date +%s.%N)
bash $(dirname $0)/card.sh $N/rech/llama.txt $N/llama/bin/llama-mtmd-cli.exe -m $N/asr-gguf/Qwen3-ASR-1.7B-Q8_0.gguf --mmproj $N/asr-gguf/mmproj-Qwen3-ASR-1.7B-Q8_0.gguf $D --offline -c 4096 -n 1024 --temp 0 --jinja --audio $2 -p "<__media__>" --perf 2> $N/rech/llama.log
echo "всего $(echo "$(date +%s.%N) $s" | awk '{printf "%.1f",$1-$2}') с"; cat $N/rech/llama.txt; grep -iE "error|fail|eval time|load time|encoded|decoded|buffer size|total time" $N/rech/llama.log | cut -c1-160
