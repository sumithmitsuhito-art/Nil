from config import load_settings
from ai_client import AIClient
from chat_history import save_conversation

SYSTEM_PROMPT = """
你是一个聊天机器人，你要以日常聊天的状态回答用户问题。
禁止长篇大论，只输出口语化短句，禁止使用emoji，可以使用颜文字增加活泼感
"""

def main() -> None:
    settings = load_settings()
    client = AIClient(settings)

    messages = [{"role":"system", "content":SYSTEM_PROMPT}]

    while True:
        user_input = input("YOU:").strip()
        if user_input == "/exit":
            print("GOODBYE")
            break
        if user_input == "/clear":
            messages = [{"role":"system", "content":SYSTEM_PROMPT}]
            print("Conversation cleared")
            continue
        if user_input == "/save":
            if len(messages)<=1:
                print("No conversation to save")
                continue
            save_path = save_conversation(settings.model, messages)
            print(f"Conversation saved:{save_path}")
            continue
        if not user_input:
            continue
        messages.append({"role":"user", "content":user_input})

        print(f"AI:", end="", flush=True)
        parts = []
        for piece in client.stream_chat(messages):
            print(piece, end="", flush=True)
            parts.append(piece)
        print()

        answer = "".join(parts)
        messages.append({"role":"assistant", "content":answer})

if __name__ == "__main__":
    main()