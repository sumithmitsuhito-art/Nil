import json
from pathlib import Path
from datetime import datetime

BASE_DIR = Path(__file__).resolve().parent
CONVERSATION_DIR = BASE_DIR/"data"/"conversations"

def save_conversation(model: str, messages: list[dict[str, str]]) -> str:
    CONVERSATION_DIR.mkdir(parents=True, exist_ok=True)

    now = datetime.now().astimezone()
    file_name = now.strftime("%Y%m%d_%H%M%S_%f")
    file_path = CONVERSATION_DIR/f"{file_name}.json"

    conversation = {
        "model":model,
        "messages":messages
    }

    with file_path.open("w", encoding="utf-8") as file:
        json.dump(
            conversation,
            file,
            ensure_ascii=False,
            indent=4
        )

    return file_path

def load_conversation(file_path: str|Path) -> dict:
    file_path = Path(file_path)

    with file_path.open("r", encoding="utf-8") as file:
        conversation = json.load(file)

    return conversation
