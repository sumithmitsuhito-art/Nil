from openai import OpenAI
from collections.abc import Iterator

from config import Settings

class AIClient:

    def __init__(self, settings: Settings):
        self.model = settings.model

        self.client = OpenAI(
            api_key=settings.api_key,
            base_url=settings.base_url
        )

    def chat(self, messages: list[dict[str, str]]) -> str:
        response = self.client.chat.completions.create(
            model=self.model,
            messages=messages           
        )

        answer = response.choices[0].message.content
        return answer or ""

    def stream_chat(self, messages: list[dict[str, str]]) -> Iterator[str]:
        with self.client.chat.completions.create(
            model=self.model,
            messages=messages,
            stream=True
        ) as steam:
            for chunk in steam:
                if not chunk.choices:
                    continue
                content = chunk.choices[0].delta.content

                if content:
                    yield content



