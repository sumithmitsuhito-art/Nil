from dataclasses import dataclass
import os

from dotenv import load_dotenv

@dataclass(frozen=True)
class Settings:
    api_key: str
    base_url: str
    model: str

def load_settings() -> Settings:
    load_dotenv()

    api_key = os.getenv("API_KEY")
    base_url = os.getenv("BASE_URL", "https://api.deepseek.com")
    model = os.getenv("MODEL", "deepseek-flash")

    if not api_key:
        raise ValueError("Missing api_key")

    return Settings(
        api_key=api_key,
        base_url=base_url,
        model=model 
    )
