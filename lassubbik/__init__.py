APP_NAME = "LasSubbik"
__version__ = "2.0.2"      # только цифры: по ним программа сравнивает версии при обновлении


def shown(version: str = "") -> str:
    """Номер версии так, как его видит человек: с буквой b впереди (b2.0.2)."""
    return "b" + (version or __version__).lstrip("bB")
