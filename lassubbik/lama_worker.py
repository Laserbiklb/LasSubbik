"""Отдельный процесс для умной заливки на видеокарте.

Запускается с библиотекой onnxruntime-directml или onnxruntime-gpu (CUDA, флаг --cuda); она лежит в своей папке
и подключается через PYTHONPATH,
поэтому основная программа продолжает работать на обычной версии. Обмен — сырыми байтами через stdin/stdout:
на входе картинка 512×512×3 и маска 512×512, на выходе картинка 512×512×3.
"""
import sys

import numpy as np

NET = 512


def dml_model(path: str) -> str:
    """Копия модели, которую понимает DirectML.

    В модели 144 умножения матриц над пятимерными данными, а DirectML умеет не больше четырёх измерений
    («Параметр задан неверно»). Каждое такое умножение A·B, где B имеет форму […, h, 1], заменяется на равное ему
    B′·Aᵀ над четырёхмерными данными: убрали последнюю единичную ось, умножили, вернули ось обратно.
    Копия делается один раз и лежит рядом с исходной моделью."""
    import os
    fixed = os.path.splitext(path)[0] + "_dml.onnx"
    if os.path.exists(fixed) and os.path.getmtime(fixed) >= os.path.getmtime(path):
        return fixed
    import onnx
    from onnx import helper, shape_inference
    model = onnx.load(path)
    known = shape_inference.infer_shapes(model)
    rank = {v.name: len(v.type.tensor_type.shape.dim) for v in list(known.graph.value_info) + list(known.graph.input)}
    rank.update({i.name: len(i.dims) for i in model.graph.initializer})
    axis = "lassubbik_last_axis"
    model.graph.initializer.append(helper.make_tensor(axis, onnx.TensorProto.INT64, [1], [-1]))
    nodes, changed = [], 0
    for node in model.graph.node:
        if node.op_type == "MatMul" and rank.get(node.input[0]) == 2 and rank.get(node.input[1]) == 5:
            a, b, out, tag = node.input[0], node.input[1], node.output[0], f"lassubbik_mm{changed}"
            nodes.append(helper.make_node("Squeeze", [b, axis], [tag + "_b4"], name=tag + "_squeeze"))
            nodes.append(helper.make_node("Transpose", [a], [tag + "_at"], perm=[1, 0], name=tag + "_transpose"))
            nodes.append(helper.make_node("MatMul", [tag + "_b4", tag + "_at"], [tag + "_m4"], name=node.name))
            nodes.append(helper.make_node("Unsqueeze", [tag + "_m4", axis], [out], name=tag + "_unsqueeze"))
            changed += 1
        else:
            nodes.append(node)
    del model.graph.node[:]
    model.graph.node.extend(nodes)
    onnx.save(model, fixed + ".part")
    os.replace(fixed + ".part", fixed)
    sys.stderr.write(f"model for DirectML written: {changed} MatMul nodes rewritten\n")
    sys.stderr.flush()
    return fixed


def cuda_libraries() -> None:
    """Библиотеки NVIDIA лежат в пакетах nvidia/… рядом с onnxruntime-gpu. Windows сама их там не найдёт,
    поэтому подгружаем их заранее: дальше onnxruntime найдёт их уже загруженными."""
    import ctypes
    import glob
    import os
    roots = [p for p in os.environ.get("PYTHONPATH", "").split(os.pathsep) if p and os.path.isdir(os.path.join(p, "nvidia"))]
    folders = []                                   # nvidia/<пакет>/bin или nvidia/cu13/bin/x86_64 — смотря как упакованы
    for root in roots:
        for folder, _dirs, names in os.walk(os.path.join(root, "nvidia")):
            if any(n.lower().endswith(".dll") for n in names):
                folders.append(folder)
    for folder in folders:
        os.add_dll_directory(folder)
    os.environ["PATH"] = os.pathsep.join(folders + [os.environ.get("PATH", "")])
    # главные библиотеки по порядку зависимостей; части cuDNN (cudnn_*) она сама найдёт по PATH, когда понадобятся
    order = ("cudart", "nvJitLink", "nvrtc", "cublasLt", "cublas", "cufft", "curand", "cudnn64")
    rank = lambda f: next((i for i, n in enumerate(order) if os.path.basename(f).startswith(n)), None)  # noqa: E731
    files = sorted((f for d in folders for f in glob.glob(os.path.join(d, "*.dll")) if rank(f) is not None), key=rank)
    for f in files:
        try:
            ctypes.WinDLL(f)
        except OSError as exc:
            sys.stderr.write(f"could not load {os.path.basename(f)}: {exc}\n")


def main() -> int:
    out = sys.stdout.buffer
    cuda = "--cuda" in sys.argv
    try:
        if cuda and sys.platform == "win32":
            cuda_libraries()
        import onnxruntime as ort
        options = ort.SessionOptions()
        if cuda:
            if "CUDAExecutionProvider" not in ort.get_available_providers():
                out.write(b"FAIL no CUDA provider in this onnxruntime\n")
                out.flush()
                return 2
            providers = [("CUDAExecutionProvider", {"cudnn_conv_algo_search": "EXHAUSTIVE"})]
        else:
            providers = [p for p in ("DmlExecutionProvider",) if p in ort.get_available_providers()]
        # Размер картинки у сети и так постоянный (512×512); если закрепить и число картинок (по одной), то всё,
        # что сеть каждый раз заново строит из размеров (таблицы синусов и косинусов для частотной части —
        # больше пяти тысяч мелких операций), считается один раз при загрузке. На видеокарте эти мелочи шли
        # процессором с перекладыванием данных туда-обратно.
        options.add_free_dimension_override_by_name("batch", 1)
        options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
        if providers and not cuda:                 # так требует DirectML
            options.enable_mem_pattern = False
            options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
        elif not providers and "--allow-cpu" not in sys.argv:
            out.write(b"FAIL no DirectML provider in this onnxruntime\n")
            out.flush()
            return 2
        path = sys.argv[1]
        if providers and not cuda:
            try:
                path = dml_model(path)             # модель, переписанная под ограничения DirectML
            except Exception as exc:  # noqa: BLE001 — нет библиотеки onnx или не хватило места: пробуем исходную
                sys.stderr.write(f"could not prepare the model for DirectML: {type(exc).__name__}: {exc}\n")
        session = ort.InferenceSession(path, sess_options=options, providers=providers + ["CPUExecutionProvider"])
        names = [i.name for i in session.get_inputs()]

        def run(image: np.ndarray, hole: np.ndarray) -> np.ndarray:
            feed = {names[0]: (image.astype(np.float32) / 255.0).transpose(2, 0, 1)[None], names[1]: hole.astype(np.float32)[None, None]}
            result = session.run(None, feed)[0][0].transpose(1, 2, 0)
            if not np.isfinite(result).all():
                raise RuntimeError("network returned broken values")
            return np.clip(np.rint(result), 0, 255).astype(np.uint8)

        probe = np.full((NET, NET, 3), 128, dtype=np.uint8)
        hole = np.zeros((NET, NET), dtype=np.uint8)
        hole[200:300, 200:300] = 1
        answer = run(probe, hole)                  # пробный запуск: видеокарта должна выдать разумную картинку
        if abs(float(answer.mean()) - 128) > 40:
            raise RuntimeError("test picture came back wrong")
        used = session.get_providers()[0]
        if cuda and used != "CUDAExecutionProvider":   # без нужных библиотек onnxruntime молча уходит на процессор
            raise RuntimeError(f"CUDA did not start, session runs on {used}")
        import time
        sys.stderr.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} worker ready on {used}, model {path}\n")
        sys.stderr.flush()
        out.write(f"READY {used}\n".encode())
        out.flush()
    except Exception as exc:  # noqa: BLE001
        out.write(f"FAIL {type(exc).__name__}: {exc}".replace("\n", " ").encode("utf-8", "replace")[:900] + b"\n")
        out.flush()
        return 3
    one = NET * NET * 3 + NET * NET
    stdin = sys.stdin.buffer
    batch_ok = False                               # число картинок закреплено: по одной

    def run_many(images: list, holes: list) -> list:
        """Все картинки одним запуском; если видеокарта так не умеет — по одной."""
        nonlocal batch_ok
        if batch_ok and len(images) > 1:
            try:
                feed = {names[0]: np.stack([(im.astype(np.float32) / 255.0).transpose(2, 0, 1) for im in images]),
                        names[1]: np.stack([h.astype(np.float32)[None] for h in holes])}
                result = session.run(None, feed)[0]
                if result.shape[0] == len(images) and np.isfinite(result).all():
                    return [np.clip(np.rint(r.transpose(1, 2, 0)), 0, 255).astype(np.uint8) for r in result]
            except Exception:  # noqa: BLE001
                pass
            batch_ok = False
        return [run(im, h) for im, h in zip(images, holes)]

    while True:
        head = stdin.read(1)
        if len(head) < 1:                          # основная программа закрылась
            return 0
        count = head[0]
        data = stdin.read(one * count)
        if len(data) < one * count:
            return 0
        images = [np.frombuffer(data, dtype=np.uint8, count=NET * NET * 3, offset=one * i).reshape(NET, NET, 3) for i in range(count)]
        holes = [np.frombuffer(data, dtype=np.uint8, count=NET * NET, offset=one * i + NET * NET * 3).reshape(NET, NET) for i in range(count)]
        try:
            out.write(b"\x01" + b"".join(r.tobytes() for r in run_many(images, holes)))
        except Exception:  # noqa: BLE001
            out.write(b"\x00" + bytes(NET * NET * 3 * count))
        out.flush()


if __name__ == "__main__":
    sys.exit(main())
